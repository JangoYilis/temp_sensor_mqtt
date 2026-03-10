idf_component_register(
    SRCS "main.c" "bme280/bme280.c" "wifi.c" "mqtt.c" "nvs_config.c" "captive_portal.c"
    INCLUDE_DIRS "." "bme280"
)
