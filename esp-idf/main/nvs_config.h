#pragma once

#include "esp_err.h"
#include <stdbool.h>

// Max lengths for stored credentials
#define NVS_SSID_MAX        32
#define NVS_PASS_MAX        64
#define NVS_BROKER_MAX      128
#define NVS_MQTT_USER_MAX   64
#define NVS_MQTT_PASS_MAX   64

typedef struct {
    char ssid[NVS_SSID_MAX];
    char password[NVS_PASS_MAX];
} wifi_creds_t;

typedef struct {
    char broker[NVS_BROKER_MAX];
    char username[NVS_MQTT_USER_MAX];
    char password[NVS_MQTT_PASS_MAX];
} mqtt_creds_t;

esp_err_t nvs_config_init(void);
bool      nvs_config_has_wifi(void);
esp_err_t nvs_config_get_wifi(wifi_creds_t *creds);
esp_err_t nvs_config_set_wifi(const char *ssid, const char *password);
esp_err_t nvs_config_get_mqtt(mqtt_creds_t *creds);
esp_err_t nvs_config_set_mqtt(const char *broker, const char *username, const char *password);
esp_err_t nvs_config_clear(void);
