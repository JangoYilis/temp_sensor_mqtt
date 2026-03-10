#include "bme280.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "BME280";

// ==========================================
// I2C helpers
// ==========================================

static esp_err_t bme280_write_reg(bme280_dev_t *dev, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_write_to_device(dev->i2c_port, dev->addr, buf, 2,
                                      pdMS_TO_TICKS(100));
}

static esp_err_t bme280_read_regs(bme280_dev_t *dev, uint8_t reg,
                                   uint8_t *data, size_t len)
{
    return i2c_master_write_read_device(dev->i2c_port, dev->addr,
                                        &reg, 1, data, len,
                                        pdMS_TO_TICKS(100));
}

// ==========================================
// Calibration data
// ==========================================

static esp_err_t bme280_read_calibration(bme280_dev_t *dev)
{
    uint8_t buf[26];
    esp_err_t ret;

    // Read T1..T3 and P1..P9 from 0x88 (26 bytes)
    ret = bme280_read_regs(dev, BME280_REG_CALIB_T1, buf, 26);
    if (ret != ESP_OK) return ret;

    dev->calib.dig_T1 = (uint16_t)(buf[1] << 8 | buf[0]);
    dev->calib.dig_T2 = (int16_t)(buf[3] << 8 | buf[2]);
    dev->calib.dig_T3 = (int16_t)(buf[5] << 8 | buf[4]);

    dev->calib.dig_P1 = (uint16_t)(buf[7] << 8 | buf[6]);
    dev->calib.dig_P2 = (int16_t)(buf[9] << 8 | buf[8]);
    dev->calib.dig_P3 = (int16_t)(buf[11] << 8 | buf[10]);
    dev->calib.dig_P4 = (int16_t)(buf[13] << 8 | buf[12]);
    dev->calib.dig_P5 = (int16_t)(buf[15] << 8 | buf[14]);
    dev->calib.dig_P6 = (int16_t)(buf[17] << 8 | buf[16]);
    dev->calib.dig_P7 = (int16_t)(buf[19] << 8 | buf[18]);
    dev->calib.dig_P8 = (int16_t)(buf[21] << 8 | buf[20]);
    dev->calib.dig_P9 = (int16_t)(buf[23] << 8 | buf[22]);

    // Read H1 from 0xA1 (1 byte)
    uint8_t h1;
    ret = bme280_read_regs(dev, BME280_REG_CALIB_H1, &h1, 1);
    if (ret != ESP_OK) return ret;
    dev->calib.dig_H1 = h1;

    // Read H2..H6 from 0xE1 (7 bytes)
    uint8_t hbuf[7];
    ret = bme280_read_regs(dev, BME280_REG_CALIB_H2, hbuf, 7);
    if (ret != ESP_OK) return ret;

    dev->calib.dig_H2 = (int16_t)(hbuf[1] << 8 | hbuf[0]);
    dev->calib.dig_H3 = hbuf[2];
    dev->calib.dig_H4 = (int16_t)((hbuf[3] << 4) | (hbuf[4] & 0x0F));
    dev->calib.dig_H5 = (int16_t)((hbuf[5] << 4) | (hbuf[4] >> 4));
    dev->calib.dig_H6 = (int8_t)hbuf[6];

    ESP_LOGI(TAG, "Calibration data loaded");
    return ESP_OK;
}

// ==========================================
// Compensation formulas (from Bosch datasheet)
// ==========================================

static float bme280_compensate_temperature(bme280_dev_t *dev, int32_t adc_T)
{
    int32_t var1, var2;

    var1 = ((((adc_T >> 3) - ((int32_t)dev->calib.dig_T1 << 1))) *
            ((int32_t)dev->calib.dig_T2)) >> 11;

    var2 = (((((adc_T >> 4) - ((int32_t)dev->calib.dig_T1)) *
              ((adc_T >> 4) - ((int32_t)dev->calib.dig_T1))) >> 12) *
            ((int32_t)dev->calib.dig_T3)) >> 14;

    dev->t_fine = var1 + var2;
    float T = (dev->t_fine * 5 + 128) >> 8;
    return T / 100.0f;
}

static float bme280_compensate_pressure(bme280_dev_t *dev, int32_t adc_P)
{
    int64_t var1, var2, p;

    var1 = ((int64_t)dev->t_fine) - 128000;
    var2 = var1 * var1 * (int64_t)dev->calib.dig_P6;
    var2 = var2 + ((var1 * (int64_t)dev->calib.dig_P5) << 17);
    var2 = var2 + (((int64_t)dev->calib.dig_P4) << 35);
    var1 = ((var1 * var1 * (int64_t)dev->calib.dig_P3) >> 8) +
           ((var1 * (int64_t)dev->calib.dig_P2) << 12);
    var1 = (((((int64_t)1) << 47) + var1)) * ((int64_t)dev->calib.dig_P1) >> 33;

    if (var1 == 0) return 0.0f;

    p = 1048576 - adc_P;
    p = (((p << 31) - var2) * 3125) / var1;
    var1 = (((int64_t)dev->calib.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
    var2 = (((int64_t)dev->calib.dig_P8) * p) >> 19;
    p = ((p + var1 + var2) >> 8) + (((int64_t)dev->calib.dig_P7) << 4);

    return (float)p / 25600.0f;  // Pa -> hPa
}

static float bme280_compensate_humidity(bme280_dev_t *dev, int32_t adc_H)
{
    int32_t v_x1_u32r;

    v_x1_u32r = (dev->t_fine - ((int32_t)76800));
    v_x1_u32r = (((((adc_H << 14) - (((int32_t)dev->calib.dig_H4) << 20) -
                    (((int32_t)dev->calib.dig_H5) * v_x1_u32r)) +
                   ((int32_t)16384)) >> 15) *
                 (((((((v_x1_u32r * ((int32_t)dev->calib.dig_H6)) >> 10) *
                      (((v_x1_u32r * ((int32_t)dev->calib.dig_H3)) >> 11) +
                       ((int32_t)32768))) >> 10) +
                    ((int32_t)2097152)) * ((int32_t)dev->calib.dig_H2) + 8192) >> 14));

    v_x1_u32r = (v_x1_u32r - (((((v_x1_u32r >> 15) * (v_x1_u32r >> 15)) >> 7) *
                                ((int32_t)dev->calib.dig_H1)) >> 4));

    v_x1_u32r = (v_x1_u32r < 0) ? 0 : v_x1_u32r;
    v_x1_u32r = (v_x1_u32r > 419430400) ? 419430400 : v_x1_u32r;

    float H = (v_x1_u32r >> 12);
    return H / 1024.0f;
}

// ==========================================
// Public API
// ==========================================

esp_err_t bme280_init(bme280_dev_t *dev)
{
    esp_err_t ret;

    // Configure I2C master
    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = BME280_I2C_SDA,
        .scl_io_num = BME280_I2C_SCL,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = BME280_I2C_FREQ_HZ,
    };

    ret = i2c_param_config(BME280_I2C_PORT, &conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C config failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = i2c_driver_install(BME280_I2C_PORT, I2C_MODE_MASTER, 0, 0, 0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C driver install failed: %s", esp_err_to_name(ret));
        return ret;
    }

    // Setup device
    dev->i2c_port = BME280_I2C_PORT;
    dev->addr = BME280_I2C_ADDR;
    dev->t_fine = 0;

    // Check chip ID
    uint8_t chip_id = 0;
    ret = bme280_read_regs(dev, BME280_REG_CHIP_ID, &chip_id, 1);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read chip ID: %s", esp_err_to_name(ret));
        return ret;
    }

    if (chip_id != BME280_CHIP_ID) {
        ESP_LOGE(TAG, "Wrong chip ID: 0x%02X (expected 0x%02X)", chip_id, BME280_CHIP_ID);
        return ESP_ERR_NOT_FOUND;
    }

    ESP_LOGI(TAG, "BME280 found! Chip ID: 0x%02X", chip_id);

    // Soft reset
    ret = bme280_write_reg(dev, BME280_REG_RESET, BME280_RESET_VALUE);
    if (ret != ESP_OK) return ret;
    vTaskDelay(pdMS_TO_TICKS(50));

    // Read calibration data
    ret = bme280_read_calibration(dev);
    if (ret != ESP_OK) return ret;

    // Configure: humidity oversampling x2
    ret = bme280_write_reg(dev, BME280_REG_CTRL_HUM, BME280_OS_2X);
    if (ret != ESP_OK) return ret;

    // Configure: filter x4, standby 500ms
    uint8_t config_val = (BME280_STBY_500MS << 5) | (BME280_FILTER_4 << 2);
    ret = bme280_write_reg(dev, BME280_REG_CONFIG, config_val);
    if (ret != ESP_OK) return ret;

    // Configure: temp x2, press x2, normal mode
    uint8_t ctrl_meas = (BME280_OS_2X << 5) | (BME280_OS_2X << 2) | BME280_MODE_NORMAL;
    ret = bme280_write_reg(dev, BME280_REG_CTRL_MEAS, ctrl_meas);
    if (ret != ESP_OK) return ret;

    ESP_LOGI(TAG, "BME280 initialized successfully");
    return ESP_OK;
}

esp_err_t bme280_read(bme280_dev_t *dev, bme280_data_t *data)
{
    uint8_t buf[8];  // press[3] + temp[3] + hum[2]
    esp_err_t ret;

    ret = bme280_read_regs(dev, BME280_REG_DATA_START, buf, 8);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read data: %s", esp_err_to_name(ret));
        return ret;
    }

    // Parse raw ADC values
    int32_t adc_P = ((int32_t)buf[0] << 12) | ((int32_t)buf[1] << 4) | (buf[2] >> 4);
    int32_t adc_T = ((int32_t)buf[3] << 12) | ((int32_t)buf[4] << 4) | (buf[5] >> 4);
    int32_t adc_H = ((int32_t)buf[6] << 8)  | (int32_t)buf[7];

    // Compensate (temperature must be first — sets t_fine)
    data->temperature = bme280_compensate_temperature(dev, adc_T);
    data->pressure    = bme280_compensate_pressure(dev, adc_P);
    data->humidity    = bme280_compensate_humidity(dev, adc_H);

    return ESP_OK;
}
