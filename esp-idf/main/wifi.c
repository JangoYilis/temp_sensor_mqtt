#include "wifi.h"
#include "config.h"

#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_random.h"

static const char *TAG = "WIFI";

#define WIFI_CONNECTED_BIT  BIT0
#define WIFI_DISCONNECTED   BIT1
#define RETRY_DELAY_MS      2000
#define WIFI_RESTART_AFTER  30      // 30 retries * 2s = 60s → restart WiFi radio
#define ESP_RESTART_AFTER   90      // 90 retries * 2s = 180s → reboot ESP (was 60/120s, now 3 min)

static EventGroupHandle_t s_wifi_event_group;
static volatile int s_retry_num = 0;
static volatile bool s_wifi_connected = false;
static esp_timer_handle_t s_retry_timer;

static void retry_timer_cb(void *arg)
{
    if (s_retry_num >= ESP_RESTART_AFTER) {
        ESP_LOGE(TAG, "WiFi failed after %d retries (3 min), rebooting ESP...", s_retry_num);
        esp_restart();
        return;
    }

    if (s_retry_num == WIFI_RESTART_AFTER) {
        ESP_LOGW(TAG, "WiFi failed after %d retries (1 min), restarting WiFi radio...", s_retry_num);
        esp_wifi_stop();
        // Give router time to clean up old association
        vTaskDelay(pdMS_TO_TICKS(3000));
        esp_wifi_start();  // triggers STA_START → esp_wifi_connect()
        s_retry_num++;
        return;
    }

    ESP_LOGW(TAG, "Retrying WiFi (%d)...", s_retry_num);
    esp_wifi_connect();
}

static void event_handler(void *arg, esp_event_base_t event_base,
                           int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_connected = false;
        xEventGroupSetBits(s_wifi_event_group, WIFI_DISCONNECTED);
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        s_retry_num++;
        esp_timer_stop(s_retry_timer);  // stop if already running
        esp_timer_start_once(s_retry_timer, RETRY_DELAY_MS * 1000);
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Connected! IP: " IPSTR, IP2STR(&event->ip_info.ip));
        s_retry_num = 0;
        s_wifi_connected = true;
        xEventGroupClearBits(s_wifi_event_group, WIFI_DISCONNECTED);
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

esp_err_t wifi_init_sta(const char *ssid, const char *password)
{
    s_wifi_event_group = xEventGroupCreate();

    esp_timer_create_args_t timer_args = {
        .callback = retry_timer_cb,
        .name = "wifi_retry",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_retry_timer));

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *sta = esp_netif_create_default_wifi_sta();
    // Dynamic hostname from MAC
    uint8_t mac[6];
    char hostname[32];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(hostname, sizeof(hostname), "%s_%02x%02x%02x",
             DEVICE_NAME_PREFIX, mac[3], mac[4], mac[5]);
    esp_netif_set_hostname(sta, hostname);

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL, NULL));

    wifi_config_t wifi_config = {0};
    strncpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid) - 1);
    strncpy((char *)wifi_config.sta.password, password, sizeof(wifi_config.sta.password) - 1);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));

    // Disable power save — more stable connection, worth the extra ~20mA
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Connecting to %s...", ssid);

    xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT,
        pdFALSE, pdFALSE, portMAX_DELAY);

    ESP_LOGI(TAG, "WiFi connected to %s", ssid);
    return ESP_OK;
}

bool wifi_is_connected(void)
{
    return s_wifi_connected;
}
