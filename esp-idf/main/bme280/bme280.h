#pragma once

#include "esp_err.h"
#include "driver/i2c.h"

// ==========================================
// BME280 I2C Driver for ESP-IDF
// ==========================================

// Default I2C address (SDO pin to GND = 0x76, SDO to VCC = 0x77)
#define BME280_I2C_ADDR         0x76

// Chip ID
#define BME280_CHIP_ID          0x60

// I2C config
#define BME280_I2C_PORT         I2C_NUM_0
#define BME280_I2C_SDA          GPIO_NUM_8
#define BME280_I2C_SCL          GPIO_NUM_9
#define BME280_I2C_FREQ_HZ     100000   // 100 kHz

// Registers
#define BME280_REG_CHIP_ID      0xD0
#define BME280_REG_RESET        0xE0
#define BME280_REG_CTRL_HUM     0xF2
#define BME280_REG_STATUS       0xF3
#define BME280_REG_CTRL_MEAS    0xF4
#define BME280_REG_CONFIG       0xF5
#define BME280_REG_DATA_START   0xF7   // 8 bytes: press[3] + temp[3] + hum[2]

// Calibration registers
#define BME280_REG_CALIB_T1     0x88   // T1..T3, P1..P9 (0x88..0xA1)
#define BME280_REG_CALIB_H1     0xA1   // H1
#define BME280_REG_CALIB_H2     0xE1   // H2..H6 (0xE1..0xE7)

// Oversampling
#define BME280_OS_SKIP          0x00
#define BME280_OS_1X            0x01
#define BME280_OS_2X            0x02
#define BME280_OS_4X            0x03
#define BME280_OS_8X            0x04
#define BME280_OS_16X           0x05

// Mode
#define BME280_MODE_SLEEP       0x00
#define BME280_MODE_FORCED      0x01
#define BME280_MODE_NORMAL      0x03

// Standby time (for normal mode)
#define BME280_STBY_0_5MS       0x00
#define BME280_STBY_62_5MS      0x01
#define BME280_STBY_125MS       0x02
#define BME280_STBY_250MS       0x03
#define BME280_STBY_500MS       0x04
#define BME280_STBY_1000MS      0x05

// Filter coefficient
#define BME280_FILTER_OFF       0x00
#define BME280_FILTER_2         0x01
#define BME280_FILTER_4         0x02
#define BME280_FILTER_8         0x03
#define BME280_FILTER_16        0x04

// Reset value
#define BME280_RESET_VALUE      0xB6

// Calibration data struct
typedef struct {
    // Temperature
    uint16_t dig_T1;
    int16_t  dig_T2;
    int16_t  dig_T3;
    // Pressure
    uint16_t dig_P1;
    int16_t  dig_P2;
    int16_t  dig_P3;
    int16_t  dig_P4;
    int16_t  dig_P5;
    int16_t  dig_P6;
    int16_t  dig_P7;
    int16_t  dig_P8;
    int16_t  dig_P9;
    // Humidity
    uint8_t  dig_H1;
    int16_t  dig_H2;
    uint8_t  dig_H3;
    int16_t  dig_H4;
    int16_t  dig_H5;
    int8_t   dig_H6;
} bme280_calib_t;

// Measurement result
typedef struct {
    float temperature;  // °C
    float humidity;     // %
    float pressure;     // hPa
} bme280_data_t;

// Device handle
typedef struct {
    i2c_port_t i2c_port;
    uint8_t addr;
    bme280_calib_t calib;
    int32_t t_fine;     // Fine temperature for pressure/humidity compensation
} bme280_dev_t;

/**
 * Initialize I2C bus and BME280 sensor
 * @return ESP_OK on success
 */
esp_err_t bme280_init(bme280_dev_t *dev);

/**
 * Read temperature, humidity, and pressure
 * @param dev   Device handle (initialized)
 * @param data  Output: measurement results
 * @return ESP_OK on success
 */
esp_err_t bme280_read(bme280_dev_t *dev, bme280_data_t *data);
