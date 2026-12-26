#include <stdlib.h>
#include <string.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rc522_spi.h"

static const char *TAG = "RC522_SPI";

#define RC522_DEFAULT_CLOCK_HZ  4000000
#define RC522_POWERDOWN_BIT     0x10U
#define RC522_ANTENNA_BITS      0x03U
#define RC522_CRYPTO1_ON_BIT    0x08U
#define RC522_MF_ACK            0x0AU

struct rc522_dev {
    spi_host_device_t spi_host;
    spi_device_handle_t spi_dev;
    int pin_rst;
    bool bus_initialized;
};

/* ============================================================================
 * Low-level SPI Register HAL (P1-T3)
 * ============================================================================ */
esp_err_t rc522_write_reg(rc522_handle_t handle, uint8_t reg, uint8_t val)
{
    if (handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    spi_transaction_t t = {
        .flags = SPI_TRANS_USE_TXDATA,
        .length = 16,
        .tx_data = { rc522_spi_addr_write(reg), val, 0, 0 },
    };
    return spi_device_polling_transmit(handle->spi_dev, &t);
}

esp_err_t rc522_read_reg(rc522_handle_t handle, uint8_t reg, uint8_t *out_val)
{
    if (handle == NULL || out_val == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    spi_transaction_t t = {
        .flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA,
        .length = 16,
        .tx_data = { rc522_spi_addr_read(reg), 0x00U, 0, 0 },
    };
    esp_err_t err = spi_device_polling_transmit(handle->spi_dev, &t);
    if (err == ESP_OK) {
        *out_val = t.rx_data[1];
    }
    return err;
}

esp_err_t rc522_set_bitmask(rc522_handle_t handle, uint8_t reg, uint8_t mask)
{
    uint8_t cur = 0;
    esp_err_t err = rc522_read_reg(handle, reg, &cur);
    return (err == ESP_OK) ? rc522_write_reg(handle, reg, (uint8_t)(cur | mask)) : err;
}

esp_err_t rc522_clear_bitmask(rc522_handle_t handle, uint8_t reg, uint8_t mask)
{
    uint8_t cur = 0;
    esp_err_t err = rc522_read_reg(handle, reg, &cur);
    return (err == ESP_OK) ? rc522_write_reg(handle, reg, (uint8_t)(cur & (uint8_t)(~mask))) : err;
}

esp_err_t rc522_get_version(rc522_handle_t handle, uint8_t *out_version)
{
    return rc522_read_reg(handle, RC522_REG_VERSION, out_version);
}

esp_err_t rc522_set_rx_gain(rc522_handle_t handle, uint8_t gain)
{
    if (handle == NULL || gain > 7U) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t cur = 0;
    esp_err_t err = rc522_read_reg(handle, RC522_REG_RF_CFG, &cur);
    return (err == ESP_OK) ? rc522_write_reg(handle, RC522_REG_RF_CFG, rc522_calc_rf_cfg(cur, gain)) : err;
}

esp_err_t rc522_get_rx_gain(rc522_handle_t handle, uint8_t *out_gain)
{
    if (handle == NULL || out_gain == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t val = 0;
    esp_err_t err = rc522_read_reg(handle, RC522_REG_RF_CFG, &val);
    if (err == ESP_OK) {
        *out_gain = (uint8_t)((val >> 4) & 0x07U);
    }
    return err;
}

esp_err_t rc522_antenna_on(rc522_handle_t handle)
{
    return rc522_set_bitmask(handle, RC522_REG_TX_CONTROL, RC522_ANTENNA_BITS);
}

esp_err_t rc522_antenna_off(rc522_handle_t handle)
{
    return rc522_clear_bitmask(handle, RC522_REG_TX_CONTROL, RC522_ANTENNA_BITS);
}

static esp_err_t rc522_hard_reset(int pin_rst)
{
    if (pin_rst < 0) {
        return ESP_OK;
    }
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << pin_rst),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io_conf);
    if (err != ESP_OK) {
        return err;
    }
    gpio_set_level(pin_rst, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(pin_rst, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
    return ESP_OK;
}

static esp_err_t rc522_soft_reset(rc522_handle_t handle)
{
    esp_err_t err = rc522_write_reg(handle, RC522_REG_COMMAND, RC522_PCD_SOFT_RESET);
    if (err != ESP_OK) {
        return err;
    }
    for (int i = 0; i < 10; i++) {
        vTaskDelay(pdMS_TO_TICKS(5));
        uint8_t cmd_reg = 0;
        err = rc522_read_reg(handle, RC522_REG_COMMAND, &cmd_reg);
        if (err != ESP_OK) {
            return err;
        }
        if ((cmd_reg & RC522_POWERDOWN_BIT) == 0U) {
            return ESP_OK;
        }
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t rc522_init(const rc522_config_t *config, rc522_handle_t *out_handle)
{
    if (config == NULL || out_handle == NULL || config->default_rx_gain > 7U) {
        return ESP_ERR_INVALID_ARG;
    }
    struct rc522_dev *dev = calloc(1, sizeof(struct rc522_dev));
    if (dev == NULL) {
        return ESP_ERR_NO_MEM;
    }
    dev->spi_host = config->spi_host;
    dev->pin_rst = config->pin_rst;

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = config->pin_mosi,
        .miso_io_num = config->pin_miso,
        .sclk_io_num = config->pin_sck,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 64,
    };
    esp_err_t err = spi_bus_initialize(config->spi_host, &bus_cfg, SPI_DMA_DISABLED);
    if (err == ESP_OK) {
        dev->bus_initialized = true;
    } else if (err == ESP_ERR_INVALID_STATE) {
        dev->bus_initialized = false;
    } else {
        goto fail;
    }

    spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = (config->clock_hz > 0) ? config->clock_hz : RC522_DEFAULT_CLOCK_HZ,
        .mode = 0,
        .spics_io_num = config->pin_cs,
        .queue_size = 4,
    };
    if ((err = spi_bus_add_device(config->spi_host, &dev_cfg, &dev->spi_dev)) != ESP_OK ||
        (err = rc522_hard_reset(config->pin_rst)) != ESP_OK ||
        (err = rc522_soft_reset(dev)) != ESP_OK) {
        goto fail;
    }

    uint8_t ver = 0;
    if ((err = rc522_get_version(dev, &ver)) != ESP_OK) {
        goto fail;
    }
    if (ver == 0x00U || ver == 0xFFU) {
        ESP_LOGE(TAG, "RC522 not detected (VersionReg=0x%02X). Check 3.3V & SPI wiring!", ver);
        err = ESP_ERR_NOT_FOUND;
        goto fail;
    }

    const char *ver_str = (ver == RC522_VERSION_2_0) ? "MFRC522 v2.0" :
                          (ver == RC522_VERSION_1_0) ? "MFRC522 v1.0" :
                          (ver == RC522_VERSION_CLONE) ? "FM17522/Clone" : "Compatible Silicon";
    ESP_LOGI(TAG, "Detected %s (VersionReg=0x%02X)", ver_str, ver);

    if ((err = rc522_write_reg(dev, RC522_REG_T_MODE, 0x80U)) != ESP_OK ||
        (err = rc522_write_reg(dev, RC522_REG_T_PRESCALER, 0xA9U)) != ESP_OK ||
        (err = rc522_write_reg(dev, RC522_REG_T_RELOAD_H, 0x03U)) != ESP_OK ||
        (err = rc522_write_reg(dev, RC522_REG_T_RELOAD_L, 0xE8U)) != ESP_OK ||
        (err = rc522_write_reg(dev, RC522_REG_TX_ASK, 0x40U)) != ESP_OK ||
        (err = rc522_write_reg(dev, RC522_REG_MODE, 0x3DU)) != ESP_OK ||
        (err = rc522_set_rx_gain(dev, config->default_rx_gain)) != ESP_OK ||
        (err = rc522_antenna_on(dev)) != ESP_OK) {
        goto fail;
    }

    *out_handle = dev;
    return ESP_OK;

fail:
    rc522_deinit(dev);
    return err;
}

esp_err_t rc522_deinit(rc522_handle_t handle)
{
    if (handle == NULL) {
        return ESP_OK;
    }
    if (handle->spi_dev != NULL) {
        spi_bus_remove_device(handle->spi_dev);
    }
    if (handle->bus_initialized) {
        spi_bus_free(handle->spi_host);
    }
    free(handle);
    return ESP_OK;
}

/* ============================================================================
 * FIFO, Hardware CRC & Transceive Engine (P1-T4)
 * ============================================================================ */
static esp_err_t rc522_write_fifo(rc522_handle_t handle, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        esp_err_t err = rc522_write_reg(handle, RC522_REG_FIFO_DATA, data[i]);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

static rc522_status_t rc522_calc_crc(rc522_handle_t handle, const uint8_t *data, size_t len,
                                     uint8_t out_crc[2])
{
    if (rc522_write_reg(handle, RC522_REG_COMMAND, RC522_PCD_IDLE) != ESP_OK ||
        rc522_write_reg(handle, RC522_REG_DIV_IRQ, 0x04U) != ESP_OK ||
        rc522_write_reg(handle, RC522_REG_FIFO_LEVEL, 0x80U) != ESP_OK ||
        rc522_write_fifo(handle, data, len) != ESP_OK ||
        rc522_write_reg(handle, RC522_REG_COMMAND, RC522_PCD_CALC_CRC) != ESP_OK) {
        return RC522_ERR_SPI;
    }

    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(25);
    while (1) {
        uint8_t irq = 0;
        if (rc522_read_reg(handle, RC522_REG_DIV_IRQ, &irq) != ESP_OK) {
            return RC522_ERR_SPI;
        }
        if ((irq & 0x04U) != 0U) {
            (void)rc522_write_reg(handle, RC522_REG_COMMAND, RC522_PCD_IDLE);
            if (rc522_read_reg(handle, RC522_REG_CRC_RES_L, &out_crc[0]) != ESP_OK ||
                rc522_read_reg(handle, RC522_REG_CRC_RES_H, &out_crc[1]) != ESP_OK) {
                return RC522_ERR_SPI;
            }
            return RC522_OK;
        }
        if ((int32_t)(xTaskGetTickCount() - deadline) >= 0) {
            (void)rc522_write_reg(handle, RC522_REG_COMMAND, RC522_PCD_IDLE);
            return RC522_ERR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

static rc522_status_t rc522_pcd_communicate(rc522_handle_t handle, uint8_t pcd_cmd,
                                            const uint8_t *tx, size_t tx_len,
                                            uint8_t *rx, size_t *rx_len,
                                            uint8_t tx_last_bits, uint8_t *rx_valid_bits)
{
    uint8_t wait_irq = (pcd_cmd == RC522_PCD_MF_AUTHENT) ? 0x10U : 0x30U;

    if (rc522_write_reg(handle, RC522_REG_COMMAND, RC522_PCD_IDLE) != ESP_OK ||
        rc522_write_reg(handle, RC522_REG_COM_IRQ, 0x7FU) != ESP_OK ||
        rc522_write_reg(handle, RC522_REG_FIFO_LEVEL, 0x80U) != ESP_OK ||
        rc522_write_fifo(handle, tx, tx_len) != ESP_OK ||
        rc522_write_reg(handle, RC522_REG_BIT_FRAMING, (uint8_t)(tx_last_bits & 0x07U)) != ESP_OK ||
        rc522_write_reg(handle, RC522_REG_COMMAND, pcd_cmd) != ESP_OK) {
        return RC522_ERR_SPI;
    }

    if (pcd_cmd == RC522_PCD_TRANSCEIVE) {
        if (rc522_set_bitmask(handle, RC522_REG_BIT_FRAMING, 0x80U) != ESP_OK) {
            return RC522_ERR_SPI;
        }
    }

    uint8_t irq = 0;
    bool completed = false;
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(40);
    while (1) {
        if (rc522_read_reg(handle, RC522_REG_COM_IRQ, &irq) != ESP_OK) {
            return RC522_ERR_SPI;
        }
        if ((irq & wait_irq) != 0U) {
            completed = true;
            break;
        }
        if ((irq & 0x01U) != 0U) {
            break; /* MFRC522 internal 25 ms timer expired */
        }
        if ((int32_t)(xTaskGetTickCount() - deadline) >= 0) {
            break; /* Hard RTOS software timeout */
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    (void)rc522_clear_bitmask(handle, RC522_REG_BIT_FRAMING, 0x80U);
    if (!completed) {
        return RC522_ERR_TIMEOUT;
    }

    uint8_t err_reg = 0;
    if (rc522_read_reg(handle, RC522_REG_ERROR, &err_reg) != ESP_OK) {
        return RC522_ERR_SPI;
    }
    if ((err_reg & 0x13U) != 0U) {
        return RC522_ERR_PROTOCOL; /* BufferOvfl | ParityErr | ProtocolErr */
    }
    if ((err_reg & 0x08U) != 0U) {
        return RC522_ERR_COLLISION;
    }

    if (rx != NULL && rx_len != NULL) {
        uint8_t fifo_n = 0;
        if (rc522_read_reg(handle, RC522_REG_FIFO_LEVEL, &fifo_n) != ESP_OK) {
            return RC522_ERR_SPI;
        }
        size_t copy_n = (fifo_n < *rx_len) ? fifo_n : *rx_len;
        for (size_t i = 0; i < copy_n; i++) {
            if (rc522_read_reg(handle, RC522_REG_FIFO_DATA, &rx[i]) != ESP_OK) {
                return RC522_ERR_SPI;
            }
        }
        *rx_len = copy_n;
    }

    if (rx_valid_bits != NULL) {
        uint8_t ctrl = 0;
        if (rc522_read_reg(handle, RC522_REG_CONTROL, &ctrl) != ESP_OK) {
            return RC522_ERR_SPI;
        }
        *rx_valid_bits = (uint8_t)(ctrl & 0x07U);
    }

    return RC522_OK;
}

/* ============================================================================
 * ISO14443A Discovery & MIFARE Classic 1K Operations (P1-T4)
 * ============================================================================ */
esp_err_t rc522_stop_crypto1(rc522_handle_t handle)
{
    return (handle != NULL) ? rc522_clear_bitmask(handle, RC522_REG_STATUS2, RC522_CRYPTO1_ON_BIT)
                            : ESP_ERR_INVALID_ARG;
}

rc522_status_t rc522_picc_halt_a(rc522_handle_t handle)
{
    if (handle == NULL) {
        return RC522_ERR_INVALID_ARG;
    }
    uint8_t buf[4] = { RC522_PICC_HLTA, 0x00U, 0, 0 };
    rc522_status_t st = rc522_calc_crc(handle, buf, 2U, &buf[2]);
    if (st != RC522_OK) {
        return st;
    }
    st = rc522_pcd_communicate(handle, RC522_PCD_TRANSCEIVE, buf, 4U, NULL, NULL, 0U, NULL);
    /* ISO14443A: PICC stays silent on valid HLTA, so timeout means success */
    return (st == RC522_ERR_TIMEOUT) ? RC522_OK : st;
}

rc522_status_t rc522_read_uid(rc522_handle_t handle, uint8_t out_uid4[4], uint8_t *out_sak)
{
    if (handle == NULL || out_uid4 == NULL) {
        return RC522_ERR_INVALID_ARG;
    }

    /* Step 1: WUPA (7-bit short frame) so cards in HALT state also respond */
    uint8_t wupa = RC522_PICC_WUPA;
    uint8_t atqa[2] = {0};
    size_t atqa_len = sizeof(atqa);
    rc522_status_t st = rc522_pcd_communicate(handle, RC522_PCD_TRANSCEIVE,
                                              &wupa, 1U, atqa, &atqa_len, 7U, NULL);
    if (st == RC522_ERR_TIMEOUT) {
        return RC522_ERR_NO_TAG;
    }
    if (st != RC522_OK || atqa_len != 2U) {
        return (st == RC522_OK) ? RC522_ERR_PROTOCOL : st;
    }

    /* Step 2: Anticollision CL1 */
    uint8_t anti_cmd[2] = { RC522_PICC_SEL_CL1, 0x20U };
    uint8_t anti_rsp[5] = {0};
    size_t anti_len = sizeof(anti_rsp);
    st = rc522_pcd_communicate(handle, RC522_PCD_TRANSCEIVE,
                               anti_cmd, 2U, anti_rsp, &anti_len, 0U, NULL);
    if (st != RC522_OK || anti_len != 5U) {
        return (st == RC522_OK) ? RC522_ERR_PROTOCOL : st;
    }
    if (!rc522_verify_uid_bcc(anti_rsp, anti_rsp[4])) {
        return RC522_ERR_CRC;
    }

    /* Step 3: Select CL1 + CRC */
    uint8_t sel_cmd[9] = { RC522_PICC_SEL_CL1, 0x70U,
                           anti_rsp[0], anti_rsp[1], anti_rsp[2], anti_rsp[3], anti_rsp[4], 0, 0 };
    if ((st = rc522_calc_crc(handle, sel_cmd, 7U, &sel_cmd[7])) != RC522_OK) {
        return st;
    }
    uint8_t sak_rsp[3] = {0};
    size_t sak_len = sizeof(sak_rsp);
    st = rc522_pcd_communicate(handle, RC522_PCD_TRANSCEIVE,
                               sel_cmd, 9U, sak_rsp, &sak_len, 0U, NULL);
    if (st != RC522_OK || sak_len != 3U) {
        return (st == RC522_OK) ? RC522_ERR_PROTOCOL : st;
    }

    uint8_t sak_crc[2] = {0};
    if ((st = rc522_calc_crc(handle, sak_rsp, 1U, sak_crc)) != RC522_OK) {
        return st;
    }
    if (sak_crc[0] != sak_rsp[1] || sak_crc[1] != sak_rsp[2]) {
        return RC522_ERR_CRC;
    }

    memcpy(out_uid4, anti_rsp, RC522_UID_CL1_SIZE);
    if (out_sak != NULL) {
        *out_sak = sak_rsp[0];
    }
    return RC522_OK;
}

static rc522_status_t rc522_mifare_auth(rc522_handle_t handle, uint8_t block_addr,
                                        const uint8_t key_a[6], const uint8_t uid4[4])
{
    uint8_t auth_buf[12];
    auth_buf[0] = RC522_PICC_MF_AUTH_KEY_A;
    auth_buf[1] = block_addr;
    memcpy(&auth_buf[2], key_a, RC522_MIFARE_KEY_SIZE);
    memcpy(&auth_buf[8], uid4, RC522_UID_CL1_SIZE);

    rc522_status_t st = rc522_pcd_communicate(handle, RC522_PCD_MF_AUTHENT,
                                              auth_buf, sizeof(auth_buf), NULL, NULL, 0U, NULL);
    if (st != RC522_OK) {
        return (st == RC522_ERR_TIMEOUT) ? RC522_ERR_AUTH_FAIL : st;
    }

    uint8_t status2 = 0;
    if (rc522_read_reg(handle, RC522_REG_STATUS2, &status2) != ESP_OK) {
        return RC522_ERR_SPI;
    }
    return ((status2 & RC522_CRYPTO1_ON_BIT) != 0U) ? RC522_OK : RC522_ERR_AUTH_FAIL;
}

static rc522_status_t rc522_mifare_transceive_ack(rc522_handle_t handle, const uint8_t *buf, size_t len)
{
    uint8_t rsp[4] = {0};
    size_t rsp_len = sizeof(rsp);
    uint8_t valid_bits = 0;
    rc522_status_t st = rc522_pcd_communicate(handle, RC522_PCD_TRANSCEIVE,
                                              buf, len, rsp, &rsp_len, 0U, &valid_bits);
    if (st != RC522_OK) {
        return st;
    }
    if (rsp_len != 1U || valid_bits != 4U || (rsp[0] & 0x0FU) != RC522_MF_ACK) {
        return RC522_ERR_NACK;
    }
    return RC522_OK;
}

rc522_status_t rc522_mifare_read_block(rc522_handle_t handle, uint8_t block_addr,
                                       const uint8_t key_a[6], uint8_t out_data16[16])
{
    if (handle == NULL || key_a == NULL || out_data16 == NULL || block_addr >= RC522_MIFARE_1K_BLOCKS) {
        return RC522_ERR_INVALID_ARG;
    }

    uint8_t uid4[4] = {0};
    rc522_status_t st = rc522_read_uid(handle, uid4, NULL);
    if (st != RC522_OK) {
        goto cleanup;
    }

    if ((st = rc522_mifare_auth(handle, block_addr, key_a, uid4)) != RC522_OK) {
        goto cleanup;
    }

    uint8_t cmd[4] = { RC522_PICC_MF_READ, block_addr, 0, 0 };
    if ((st = rc522_calc_crc(handle, cmd, 2U, &cmd[2])) != RC522_OK) {
        goto cleanup;
    }

    uint8_t rx_buf[18] = {0};
    size_t rx_len = sizeof(rx_buf);
    if ((st = rc522_pcd_communicate(handle, RC522_PCD_TRANSCEIVE, cmd, 4U, rx_buf, &rx_len, 0U, NULL)) != RC522_OK) {
        goto cleanup;
    }
    if (rx_len != 18U) {
        st = RC522_ERR_PROTOCOL;
        goto cleanup;
    }

    uint8_t crc[2] = {0};
    if ((st = rc522_calc_crc(handle, rx_buf, 16U, crc)) != RC522_OK) {
        goto cleanup;
    }
    if (crc[0] != rx_buf[16] || crc[1] != rx_buf[17]) {
        st = RC522_ERR_CRC;
        goto cleanup;
    }
    memcpy(out_data16, rx_buf, RC522_MIFARE_BLOCK_SIZE);

cleanup:
    (void)rc522_picc_halt_a(handle);
    (void)rc522_stop_crypto1(handle);
    return st;
}

rc522_status_t rc522_mifare_write_block(rc522_handle_t handle, uint8_t block_addr,
                                        const uint8_t key_a[6], const uint8_t data16[16])
{
    if (handle == NULL || key_a == NULL || data16 == NULL || block_addr >= RC522_MIFARE_1K_BLOCKS) {
        return RC522_ERR_INVALID_ARG;
    }
    /* Mandatory guard: never overwrite Block 0 (UID) or Sector Trailers (keys/access bits) */
    if (rc522_is_block_protected(block_addr)) {
        return RC522_ERR_PROTECTED_BLOCK;
    }

    uint8_t uid4[4] = {0};
    rc522_status_t st = rc522_read_uid(handle, uid4, NULL);
    if (st != RC522_OK) {
        goto cleanup;
    }

    if ((st = rc522_mifare_auth(handle, block_addr, key_a, uid4)) != RC522_OK) {
        goto cleanup;
    }

    uint8_t cmd[4] = { RC522_PICC_MF_WRITE, block_addr, 0, 0 };
    if ((st = rc522_calc_crc(handle, cmd, 2U, &cmd[2])) != RC522_OK ||
        (st = rc522_mifare_transceive_ack(handle, cmd, 4U)) != RC522_OK) {
        goto cleanup;
    }

    uint8_t payload[18];
    memcpy(payload, data16, RC522_MIFARE_BLOCK_SIZE);
    if ((st = rc522_calc_crc(handle, payload, RC522_MIFARE_BLOCK_SIZE, &payload[16])) != RC522_OK) {
        goto cleanup;
    }
    st = rc522_mifare_transceive_ack(handle, payload, sizeof(payload));

cleanup:
    (void)rc522_picc_halt_a(handle);
    (void)rc522_stop_crypto1(handle);
    return st;
}
