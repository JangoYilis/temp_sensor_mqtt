#include "mqtt.h"
#include "config.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "mqtt_client.h"
#include "esp_log.h"
#include "esp_mac.h"

static const char *TAG = "MQTT";

static esp_mqtt_client_handle_t s_client = NULL;
static volatile bool s_connected = false;

// Unique device ID based on MAC address (last 3 bytes hex)
static char s_device_id[18];     // "aabbccddeeff" (full MAC)
static char s_device_name[32];   // "smartiot_aabbcc"

// Dynamic MQTT topics (built from MAC)
static char s_state_topic[80];
static char s_avail_topic[80];
static char s_disc_temp_topic[80];
static char s_disc_hum_topic[80];
static char s_disc_press_topic[80];

// ==========================================
// HA MQTT Auto-Discovery
// ==========================================

static void build_device_identity(void)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_device_id, sizeof(s_device_id), "%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    // Device name: prefix + last 3 bytes of MAC → "smartiot_aabbcc"
    snprintf(s_device_name, sizeof(s_device_name), "%s_%02x%02x%02x",
             DEVICE_NAME_PREFIX, mac[3], mac[4], mac[5]);

    // Build MQTT topics
    snprintf(s_state_topic, sizeof(s_state_topic),
             "homeassistant/sensor/%s/state", s_device_name);
    snprintf(s_avail_topic, sizeof(s_avail_topic),
             "homeassistant/sensor/%s/availability", s_device_name);
    snprintf(s_disc_temp_topic, sizeof(s_disc_temp_topic),
             "homeassistant/sensor/%s_temperature/config", s_device_name);
    snprintf(s_disc_hum_topic, sizeof(s_disc_hum_topic),
             "homeassistant/sensor/%s_humidity/config", s_device_name);
    snprintf(s_disc_press_topic, sizeof(s_disc_press_topic),
             "homeassistant/sensor/%s_pressure/config", s_device_name);

    ESP_LOGI(TAG, "Device: %s (MAC: %s)", s_device_name, s_device_id);
}

// Shared device JSON block for HA discovery
#define DEVICE_JSON_FMT \
    "\"dev\":{" \
        "\"ids\":[\"%s\"]," \
        "\"name\":\"%s\"," \
        "\"mdl\":\"Temp & Humidity Sensor\"," \
        "\"mf\":\"SmartIOT\"" \
    "}"

static void mqtt_send_ha_discovery(void)
{
    char payload[600];
    int msg_id;

    // Clear old retained discovery to force HA to re-read device info
    esp_mqtt_client_publish(s_client, s_disc_temp_topic, "", 0, 1, 1);
    esp_mqtt_client_publish(s_client, s_disc_hum_topic, "", 0, 1, 1);
    esp_mqtt_client_publish(s_client, s_disc_press_topic, "", 0, 1, 1);
    ESP_LOGI(TAG, "Cleared old discovery, sending new...");

    // Temperature sensor
    snprintf(payload, sizeof(payload),
        "{"
            "\"name\":\"Temperature\","
            "\"uniq_id\":\"%s_temp\","
            "\"stat_t\":\"%s\","
            "\"avty_t\":\"%s\","
            "\"dev_cla\":\"temperature\","
            "\"unit_of_meas\":\"°C\","
            "\"val_tpl\":\"{{ value_json.temperature }}\","
            "\"expire_after\":300,"
            "\"sug_dsp_prc\":1,"
            DEVICE_JSON_FMT
        "}",
        s_device_id, s_state_topic, s_avail_topic, s_device_id, s_device_name);

    msg_id = esp_mqtt_client_publish(s_client, s_disc_temp_topic, payload, 0, 1, 1);
    ESP_LOGI(TAG, "Discovery temp sent, msg_id=%d", msg_id);

    // Humidity sensor
    snprintf(payload, sizeof(payload),
        "{"
            "\"name\":\"Humidity\","
            "\"uniq_id\":\"%s_hum\","
            "\"stat_t\":\"%s\","
            "\"avty_t\":\"%s\","
            "\"dev_cla\":\"humidity\","
            "\"unit_of_meas\":\"%%\","
            "\"val_tpl\":\"{{ value_json.humidity }}\","
            "\"expire_after\":300,"
            "\"sug_dsp_prc\":1,"
            DEVICE_JSON_FMT
        "}",
        s_device_id, s_state_topic, s_avail_topic, s_device_id, s_device_name);

    msg_id = esp_mqtt_client_publish(s_client, s_disc_hum_topic, payload, 0, 1, 1);
    ESP_LOGI(TAG, "Discovery humidity sent, msg_id=%d", msg_id);

    // Pressure sensor
    snprintf(payload, sizeof(payload),
        "{"
            "\"name\":\"Pressure\","
            "\"uniq_id\":\"%s_press\","
            "\"stat_t\":\"%s\","
            "\"avty_t\":\"%s\","
            "\"dev_cla\":\"atmospheric_pressure\","
            "\"unit_of_meas\":\"hPa\","
            "\"val_tpl\":\"{{ value_json.pressure }}\","
            "\"expire_after\":300,"
            "\"sug_dsp_prc\":1,"
            DEVICE_JSON_FMT
        "}",
        s_device_id, s_state_topic, s_avail_topic, s_device_id, s_device_name);

    msg_id = esp_mqtt_client_publish(s_client, s_disc_press_topic, payload, 0, 1, 1);
    ESP_LOGI(TAG, "Discovery pressure sent, msg_id=%d", msg_id);

    // Publish online status
    esp_mqtt_client_publish(s_client, s_avail_topic, "online", 0, 1, 1);
    ESP_LOGI(TAG, "HA auto-discovery configured");
}

// ==========================================
// MQTT event handler
// ==========================================

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                                int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "MQTT connected to broker");
        s_connected = true;
        mqtt_send_ha_discovery();
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "MQTT disconnected");
        s_connected = false;
        break;

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT error type: %d", event->error_handle->error_type);
        break;

    default:
        break;
    }
}

// ==========================================
// Public API
// ==========================================

esp_err_t mqtt_init(const char *broker_uri, const char *username, const char *password)
{
    build_device_identity();

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = broker_uri,
        .credentials.username = (username && username[0]) ? username : NULL,
        .credentials.authentication.password = (password && password[0]) ? password : NULL,
        .session.last_will.topic = s_avail_topic,
        .session.last_will.msg = "offline",
        .session.last_will.msg_len = 7,
        .session.last_will.qos = 1,
        .session.last_will.retain = 1,
        .session.keepalive = 30,
        .network.reconnect_timeout_ms = 5000,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (s_client == NULL) {
        ESP_LOGE(TAG, "Failed to init MQTT client");
        return ESP_FAIL;
    }

    ESP_ERROR_CHECK(esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID,
                                                    mqtt_event_handler, NULL));
    ESP_ERROR_CHECK(esp_mqtt_client_start(s_client));

    ESP_LOGI(TAG, "MQTT client started, connecting to %s...", broker_uri);
    return ESP_OK;
}

void mqtt_publish_sensor_data(float temperature, float humidity, float pressure)
{
    if (!s_connected) {
        ESP_LOGW(TAG, "MQTT not connected, skipping publish");
        return;
    }

    char payload[128];
    snprintf(payload, sizeof(payload),
             "{\"temperature\":%.2f,\"humidity\":%.2f,\"pressure\":%.2f}",
             temperature, humidity, pressure);

    int msg_id = esp_mqtt_client_publish(s_client, s_state_topic, payload, 0, 1, 0);
    if (msg_id < 0) {
        ESP_LOGE(TAG, "Publish failed!");
        s_connected = false;  // force reconnect check
    } else {
        ESP_LOGI(TAG, "Published: %s (msg_id=%d)", payload, msg_id);
    }
}

bool mqtt_is_connected(void)
{
    return s_connected;
}
