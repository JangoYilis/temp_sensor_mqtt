#include "nvs_config.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "NVS_CFG";
#define NVS_NAMESPACE "smartiot"

esp_err_t nvs_config_init(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS partition corrupted, erasing...");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    return ret;
}

bool nvs_config_has_wifi(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }

    size_t len = 0;
    esp_err_t ret = nvs_get_str(h, "wifi_ssid", NULL, &len);
    nvs_close(h);

    return (ret == ESP_OK && len > 1);  // len includes null terminator
}

esp_err_t nvs_config_get_wifi(wifi_creds_t *creds)
{
    nvs_handle_t h;
    esp_err_t ret = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (ret != ESP_OK) return ret;

    size_t len;

    len = sizeof(creds->ssid);
    ret = nvs_get_str(h, "wifi_ssid", creds->ssid, &len);
    if (ret != ESP_OK) { nvs_close(h); return ret; }

    len = sizeof(creds->password);
    ret = nvs_get_str(h, "wifi_pass", creds->password, &len);
    if (ret != ESP_OK) { nvs_close(h); return ret; }

    nvs_close(h);
    ESP_LOGI(TAG, "WiFi creds loaded: SSID='%s'", creds->ssid);
    return ESP_OK;
}

esp_err_t nvs_config_set_wifi(const char *ssid, const char *password)
{
    nvs_handle_t h;
    esp_err_t ret = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (ret != ESP_OK) return ret;

    nvs_set_str(h, "wifi_ssid", ssid);
    nvs_set_str(h, "wifi_pass", password);
    ret = nvs_commit(h);
    nvs_close(h);

    ESP_LOGI(TAG, "WiFi creds saved: SSID='%s'", ssid);
    return ret;
}

esp_err_t nvs_config_get_mqtt(mqtt_creds_t *creds)
{
    nvs_handle_t h;
    esp_err_t ret = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (ret != ESP_OK) return ret;

    size_t len;

    len = sizeof(creds->broker);
    ret = nvs_get_str(h, "mqtt_broker", creds->broker, &len);
    if (ret != ESP_OK) { nvs_close(h); return ret; }

    len = sizeof(creds->username);
    ret = nvs_get_str(h, "mqtt_user", creds->username, &len);
    if (ret != ESP_OK) {
        // Username is optional — empty string if not set
        creds->username[0] = '\0';
    }

    len = sizeof(creds->password);
    ret = nvs_get_str(h, "mqtt_pass", creds->password, &len);
    if (ret != ESP_OK) {
        creds->password[0] = '\0';
    }

    nvs_close(h);
    ESP_LOGI(TAG, "MQTT creds loaded: broker='%s', user='%s'", creds->broker, creds->username);
    return ESP_OK;
}

esp_err_t nvs_config_set_mqtt(const char *broker, const char *username, const char *password)
{
    nvs_handle_t h;
    esp_err_t ret = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (ret != ESP_OK) return ret;

    nvs_set_str(h, "mqtt_broker", broker);
    nvs_set_str(h, "mqtt_user", username ? username : "");
    nvs_set_str(h, "mqtt_pass", password ? password : "");
    ret = nvs_commit(h);
    nvs_close(h);

    ESP_LOGI(TAG, "MQTT creds saved: broker='%s'", broker);
    return ret;
}

esp_err_t nvs_config_clear(void)
{
    nvs_handle_t h;
    esp_err_t ret = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (ret != ESP_OK) return ret;

    nvs_erase_all(h);
    ret = nvs_commit(h);
    nvs_close(h);

    ESP_LOGW(TAG, "All config cleared!");
    return ret;
}
