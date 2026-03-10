#pragma once

// ==========================================
// Device configuration
// WiFi and MQTT credentials are stored in NVS
// and configured via captive portal on first boot
// ==========================================

// ---- Sensor ----
#define SENSOR_READ_INTERVAL_SEC    1     // How often to read BME280

// ---- Device identity ----
#define DEVICE_NAME                 "smartiot_sensor_temp"
#define DEVICE_FRIENDLY_NAME        "SmartIOT"
