// ==========================================
// SmartIOT Temp & Humidity Sensor
// ESP32-C3 + BME280 + WiFi + MQTT + HA
// ==========================================

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_random.h"
#include "driver/gpio.h"

#include "config.h"
#include "bme280.h"
#include "wifi.h"
#include "mqtt.h"
#include "nvs_config.h"
#include "captive_portal.h"

static const char *TAG = "MAIN";

// BOOT button on ESP32-C3 SuperMini = GPIO9
#define BOOT_BUTTON_GPIO  GPIO_NUM_9

static bool check_boot_button(void)
{
    // NOTE: On ESP32-C3, holding BOOT (GPIO9) during reset enters
    // download mode (chip never reaches app_main). So we give a
    // 3-second window AFTER boot to press the button for factory reset.

    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << BOOT_BUTTON_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
    };
    gpio_config(&cfg);

    ESP_LOGW(TAG, ">>> Press BOOT button within 3 sec for SETUP MODE <<<");

    for (int i = 0; i < 30; i++) {  // 30 x 100ms = 3 seconds
        if (gpio_get_level(BOOT_BUTTON_GPIO) == 0) {
            // Debounce: confirm press after 100ms
            vTaskDelay(pdMS_TO_TICKS(100));
            if (gpio_get_level(BOOT_BUTTON_GPIO) == 0) {
                ESP_LOGW(TAG, "BOOT button detected!");
                return true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    return false;
}

void app_main(void)
{
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, " SmartIOT Temp & Humidity Sensor");
    ESP_LOGI(TAG, "========================================");

    // ---- 1. Init NVS ----
    ESP_ERROR_CHECK(nvs_config_init());

    // ---- 2. Check if setup mode needed ----
    bool need_setup = !nvs_config_has_wifi();

    if (!need_setup && check_boot_button()) {
        ESP_LOGW(TAG, "Factory reset! Clearing config...");
        nvs_config_clear();
        need_setup = true;
    }

    if (need_setup) {
        ESP_LOGW(TAG, "No WiFi config found — starting captive portal");
        captive_portal_start();  // blocks forever, reboots after config
        return;  // never reached
    }

    // ---- 3. Load credentials from NVS ----
    wifi_creds_t wifi_creds;
    mqtt_creds_t mqtt_creds;

    if (nvs_config_get_wifi(&wifi_creds) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read WiFi creds, entering setup...");
        nvs_config_clear();
        esp_restart();
    }

    if (nvs_config_get_mqtt(&mqtt_creds) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read MQTT creds, entering setup...");
        nvs_config_clear();
        esp_restart();
    }

    // ---- 4. Init BME280 ----
    bme280_dev_t sensor;
    esp_err_t ret = bme280_init(&sensor);

    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "BME280 init failed! Check wiring:");
        ESP_LOGE(TAG, "  SDA -> GPIO8, SCL -> GPIO9");
        ESP_LOGE(TAG, "  VCC -> 3.3V,  GND -> GND");

        while (ret != ESP_OK) {
            ESP_LOGW(TAG, "Retrying BME280 in 5 seconds...");
            vTaskDelay(pdMS_TO_TICKS(5000));
            i2c_driver_delete(BME280_I2C_PORT);
            ret = bme280_init(&sensor);
        }
    }

    // ---- 5. Connect WiFi ----
    // Random delay 1-3s to avoid router collision after rapid reboots
    uint32_t boot_delay = 1000 + (esp_random() % 2000);
    ESP_LOGI(TAG, "Boot delay: %lu ms", (unsigned long)boot_delay);
    vTaskDelay(pdMS_TO_TICKS(boot_delay));

    ESP_LOGI(TAG, "Connecting to WiFi...");
    ret = wifi_init_sta(wifi_creds.ssid, wifi_creds.password);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "WiFi failed! Restarting in 10 seconds...");
        vTaskDelay(pdMS_TO_TICKS(10000));
        esp_restart();
    }

    // ---- 6. Start MQTT ----
    ESP_LOGI(TAG, "Starting MQTT client...");
    ret = mqtt_init(mqtt_creds.broker, mqtt_creds.username, mqtt_creds.password);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "MQTT init failed! Restarting in 10 seconds...");
        vTaskDelay(pdMS_TO_TICKS(10000));
        esp_restart();
    }

    // Wait for MQTT to connect and send discovery
    vTaskDelay(pdMS_TO_TICKS(3000));

    // ---- 7. Main loop ----
    #define TEMP_THRESHOLD      0.1f
    #define HUM_THRESHOLD       0.1f
    #define FORCE_PUBLISH_SEC   60
    #define MQTT_WATCHDOG_SEC   300   // 5 min without MQTT → restart ESP

    ESP_LOGI(TAG, "Sensor ready! Smart publish (dT>%.1f C, dH>%.1f %%)",
             TEMP_THRESHOLD, HUM_THRESHOLD);
    ESP_LOGI(TAG, "----------------------------------------");

    bme280_data_t data;
    float last_temp = -999.0f;
    float last_hum = -999.0f;
    uint32_t reading_num = 0;
    uint32_t publish_num = 0;
    uint32_t since_last_publish = 0;
    uint32_t uptime_hours = 0;
    int sensor_fail_count = 0;
    uint32_t mqtt_disconnect_sec = 0;

    while (1) {
        ret = bme280_read(&sensor, &data);

        if (ret != ESP_OK) {
            sensor_fail_count++;
            ESP_LOGE(TAG, "BME280 read failed (%d in a row): %s",
                     sensor_fail_count, esp_err_to_name(ret));

            if (sensor_fail_count >= 10) {
                ESP_LOGW(TAG, "Too many sensor failures, resetting I2C bus...");
                i2c_driver_delete(BME280_I2C_PORT);
                vTaskDelay(pdMS_TO_TICKS(1000));
                if (bme280_init(&sensor) == ESP_OK) {
                    ESP_LOGI(TAG, "BME280 recovered!");
                } else {
                    ESP_LOGE(TAG, "BME280 recovery failed, will retry...");
                }
                sensor_fail_count = 0;
            }

            vTaskDelay(pdMS_TO_TICKS(SENSOR_READ_INTERVAL_SEC * 1000));
            continue;
        }

        sensor_fail_count = 0;
        reading_num++;
        since_last_publish += SENSOR_READ_INTERVAL_SEC;

        float d_temp = data.temperature - last_temp;
        float d_hum = data.humidity - last_hum;
        if (d_temp < 0) d_temp = -d_temp;
        if (d_hum < 0) d_hum = -d_hum;

        bool should_publish = (d_temp >= TEMP_THRESHOLD) ||
                              (d_hum >= HUM_THRESHOLD) ||
                              (since_last_publish >= FORCE_PUBLISH_SEC);

        if (should_publish) {
            publish_num++;
            last_temp = data.temperature;
            last_hum = data.humidity;
            since_last_publish = 0;

            ESP_LOGI(TAG, "[#%lu pub:%lu] Temp: %.2f C | Hum: %.2f %% | Press: %.2f hPa",
                     (unsigned long)reading_num,
                     (unsigned long)publish_num,
                     data.temperature, data.humidity, data.pressure);

            mqtt_publish_sensor_data(data.temperature, data.humidity, data.pressure);
        }

        // MQTT watchdog: smart restart logic
        if (mqtt_is_connected()) {
            mqtt_disconnect_sec = 0;
        } else {
            mqtt_disconnect_sec += SENSOR_READ_INTERVAL_SEC;

            if (mqtt_disconnect_sec % 60 == 0) {
                ESP_LOGW(TAG, "MQTT disconnected for %lu sec, WiFi %s",
                         (unsigned long)mqtt_disconnect_sec,
                         wifi_is_connected() ? "UP" : "DOWN");
            }

            // Only reboot if WiFi is also down — means network is broken
            // If WiFi is up but MQTT down, broker is probably restarting, just wait
            if (!wifi_is_connected() && mqtt_disconnect_sec >= MQTT_WATCHDOG_SEC) {
                ESP_LOGE(TAG, "WiFi+MQTT down for %d sec, rebooting...", MQTT_WATCHDOG_SEC);
                esp_restart();
            }

            // If WiFi up but MQTT down for 10 min — something really wrong, reboot
            if (wifi_is_connected() && mqtt_disconnect_sec >= MQTT_WATCHDOG_SEC * 2) {
                ESP_LOGE(TAG, "MQTT stuck for %d sec despite WiFi UP, rebooting...",
                         MQTT_WATCHDOG_SEC * 2);
                esp_restart();
            }
        }

        // Auto-restart every 24h for stability
        if (reading_num > 0 && reading_num % (3600 / SENSOR_READ_INTERVAL_SEC) == 0) {
            uptime_hours++;
            ESP_LOGI(TAG, "Uptime: %lu hours, publishes: %lu",
                     (unsigned long)uptime_hours, (unsigned long)publish_num);

            if (uptime_hours >= 24) {
                ESP_LOGI(TAG, "24h uptime reached, restarting for stability...");
                vTaskDelay(pdMS_TO_TICKS(1000));
                esp_restart();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(SENSOR_READ_INTERVAL_SEC * 1000));
    }
}
