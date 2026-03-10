#pragma once

#include "esp_err.h"
#include <stdbool.h>

/**
 * Initialize MQTT client and connect to broker.
 * Sends HA MQTT auto-discovery config on connect.
 *
 * @param broker_uri  MQTT broker URI (e.g. "mqtt://192.168.1.100")
 * @param username    MQTT username (can be NULL or "")
 * @param password    MQTT password (can be NULL or "")
 * @return ESP_OK on success
 */
esp_err_t mqtt_init(const char *broker_uri, const char *username, const char *password);

/**
 * Publish sensor data to MQTT (HA state topic).
 */
void mqtt_publish_sensor_data(float temperature, float humidity, float pressure);

/**
 * Check if MQTT client is connected.
 */
bool mqtt_is_connected(void);
