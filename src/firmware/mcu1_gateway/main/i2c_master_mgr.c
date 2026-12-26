#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "i2c_master_mgr.h"
#include "sdkconfig.h"

static const char *TAG = "I2C_MASTER_MGR";

#define MAX_I2C_DEVS            8U
#define I2C_MAX_RETRIES         3U
#define I2C_SELECT_SETTLE_MS    2U
#define I2C_IRQ_WAIT_MS         20U
#define I2C_POLL_INTERVAL_MS    20U

typedef struct {
    bool in_use;
    uint8_t addr;
    i2c_master_dev_handle_t handle;
} i2c_dev_slot_t;

static i2c_master_bus_handle_t s_bus = NULL;
static i2c_dev_slot_t s_devs[MAX_I2C_DEVS];
static SemaphoreHandle_t s_i2c_mutex = NULL;
static uint8_t s_next_seq = 0U;

static void clear_dev_cache(void)
{
    for (size_t i = 0; i < MAX_I2C_DEVS; i++) {
        if (s_devs[i].in_use && s_devs[i].handle != NULL) {
            (void)i2c_master_bus_rm_device(s_devs[i].handle);
        }
        s_devs[i].in_use = false;
        s_devs[i].addr = 0U;
        s_devs[i].handle = NULL;
    }
}

static esp_err_t get_or_add_dev(uint8_t addr, i2c_master_dev_handle_t *out_dev)
{
    if (s_bus == NULL || out_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    for (size_t i = 0; i < MAX_I2C_DEVS; i++) {
        if (s_devs[i].in_use && s_devs[i].addr == addr) {
            *out_dev = s_devs[i].handle;
            return ESP_OK;
        }
    }
    for (size_t i = 0; i < MAX_I2C_DEVS; i++) {
        if (!s_devs[i].in_use) {
            i2c_device_config_t dev_cfg = {
                .dev_addr_length = I2C_ADDR_BIT_LEN_7,
                .device_address = addr,
                .scl_speed_hz = CONFIG_GW_I2C_FREQ_HZ,
            };
            i2c_master_dev_handle_t h = NULL;
            esp_err_t err = i2c_master_bus_add_device(s_bus, &dev_cfg, &h);
            if (err != ESP_OK) {
                return err;
            }
            s_devs[i].in_use = true;
            s_devs[i].addr = addr;
            s_devs[i].handle = h;
            *out_dev = h;
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

static esp_err_t create_bus_locked(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = CONFIG_GW_PIN_I2C_SDA,
        .scl_io_num = CONFIG_GW_PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&bus_cfg, &s_bus);
}

static esp_err_t bus_recovery_locked(void)
{
    ESP_LOGW(TAG, "Running I2C bus recovery (9x SCL pulses + STOP)...");
    clear_dev_cache();
    if (s_bus != NULL) {
        (void)i2c_del_master_bus(s_bus);
        s_bus = NULL;
    }

    gpio_config_t scl_cfg = {
        .pin_bit_mask = (1ULL << CONFIG_GW_PIN_I2C_SCL),
        .mode = GPIO_MODE_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&scl_cfg);

    gpio_config_t sda_cfg = {
        .pin_bit_mask = (1ULL << CONFIG_GW_PIN_I2C_SDA),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&sda_cfg);

    gpio_set_level(CONFIG_GW_PIN_I2C_SDA, 1);
    gpio_set_level(CONFIG_GW_PIN_I2C_SCL, 1);
    esp_rom_delay_us(10);

    for (int i = 0; i < 9; i++) {
        gpio_set_level(CONFIG_GW_PIN_I2C_SCL, 0);
        esp_rom_delay_us(5);
        gpio_set_level(CONFIG_GW_PIN_I2C_SCL, 1);
        esp_rom_delay_us(5);
        if (gpio_get_level(CONFIG_GW_PIN_I2C_SDA) == 1) {
            break;
        }
    }

    /* Emit manual STOP: SDA LOW -> SCL HIGH -> SDA HIGH */
    gpio_set_level(CONFIG_GW_PIN_I2C_SDA, 0);
    esp_rom_delay_us(5);
    gpio_set_level(CONFIG_GW_PIN_I2C_SCL, 1);
    esp_rom_delay_us(5);
    gpio_set_level(CONFIG_GW_PIN_I2C_SDA, 1);
    esp_rom_delay_us(10);

    (void)gpio_reset_pin(CONFIG_GW_PIN_I2C_SDA);
    (void)gpio_reset_pin(CONFIG_GW_PIN_I2C_SCL);

    esp_err_t err = create_bus_locked();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "I2C bus recovery complete (SDA=%d)",
                 gpio_get_level(CONFIG_GW_PIN_I2C_SDA));
    } else {
        ESP_LOGE(TAG, "I2C bus re-init after recovery failed: %s", esp_err_to_name(err));
    }
    return err;
}

static bool decode_rsp_with_resync(const uint8_t *raw, size_t raw_len,
                                   uint8_t expected_seq, i2c_rsp_frame_t *out_rsp)
{
    if (i2c_decode_rsp(raw, raw_len, out_rsp) && out_rsp->seq == expected_seq) {
        return true;
    }
    for (size_t off = 1U; off <= 24U && off + I2C_RSP_OVERHEAD <= raw_len; off++) {
        if (raw[off] == I2C_SOF_RSP &&
            i2c_decode_rsp(&raw[off], raw_len - off, out_rsp) &&
            out_rsp->seq == expected_seq) {
            return true;
        }
    }
    return false;
}

static esp_err_t read_register_locked(uint8_t addr, uint8_t reg, uint8_t *out_buf, size_t len)
{
    i2c_master_dev_handle_t dev = NULL;
    esp_err_t err = get_or_add_dev(addr, &dev);
    if (err != ESP_OK) {
        return err;
    }

    err = i2c_master_transmit(dev, &reg, 1U, 50);
    if (err != ESP_OK) {
        if (err == ESP_ERR_TIMEOUT) {
            (void)bus_recovery_locked();
        }
        return err;
    }

    /* 2-Phase Split-Transaction settle time (1 tick = 1 ms with CONFIG_FREERTOS_HZ=1000) */
    vTaskDelay(pdMS_TO_TICKS(I2C_SELECT_SETTLE_MS));

    err = i2c_master_receive(dev, out_buf, len, 100);
    if (err == ESP_ERR_TIMEOUT) {
        (void)bus_recovery_locked();
    } else if (err == ESP_OK) {
        /* Guard 1 ms so Slave finishes re-arming RX after Read STOP's I2C_INTR_SLV_COMPLETE */
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return err;
}

esp_err_t i2c_master_mgr_init(void)
{
    if (s_i2c_mutex == NULL) {
        s_i2c_mutex = xSemaphoreCreateMutex();
        if (s_i2c_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    gpio_config_t diag_cfg = {
        .pin_bit_mask = (1ULL << CONFIG_GW_PIN_I2C_SDA) |
                        (1ULL << CONFIG_GW_PIN_I2C_SCL) |
                        (1ULL << CONFIG_GW_PIN_IRQ),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&diag_cfg);
    ESP_LOGI(TAG, "Idle bus levels (ext pull-up only): SDA=%d, SCL=%d, IRQ=%d",
             gpio_get_level(CONFIG_GW_PIN_I2C_SDA),
             gpio_get_level(CONFIG_GW_PIN_I2C_SCL),
             gpio_get_level(CONFIG_GW_PIN_IRQ));
    (void)gpio_reset_pin(CONFIG_GW_PIN_I2C_SDA);
    (void)gpio_reset_pin(CONFIG_GW_PIN_I2C_SCL);

    gpio_config_t irq_cfg = {
        .pin_bit_mask = (1ULL << CONFIG_GW_PIN_IRQ),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&irq_cfg);

    xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
    esp_err_t err = create_bus_locked();
    xSemaphoreGive(s_i2c_mutex);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "I2C Master ready @ %d Hz (SDA=%d, SCL=%d, IRQ=%d)",
                 CONFIG_GW_I2C_FREQ_HZ, CONFIG_GW_PIN_I2C_SDA,
                 CONFIG_GW_PIN_I2C_SCL, CONFIG_GW_PIN_IRQ);
    }
    return err;
}

esp_err_t i2c_master_mgr_bus_recovery(void)
{
    if (s_i2c_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
    esp_err_t err = bus_recovery_locked();
    xSemaphoreGive(s_i2c_mutex);
    return err;
}

size_t i2c_master_mgr_scan_bus(uint8_t *out_addrs, size_t max_addrs)
{
    if (s_i2c_mutex == NULL || s_bus == NULL) {
        return 0U;
    }
    size_t found = 0U;
    xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
    /* Scan PRD-001 Block 3 range (0x20..0x2F) at CONFIG_GW_I2C_FREQ_HZ (avoiding i2c_master_probe's hardcoded 100 kHz) */
    for (uint8_t addr = 0x20U; addr <= 0x2FU; addr++) {
        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = addr,
            .scl_speed_hz = CONFIG_GW_I2C_FREQ_HZ,
        };
        i2c_master_dev_handle_t dev = NULL;
        if (i2c_master_bus_add_device(s_bus, &dev_cfg, &dev) != ESP_OK) {
            continue;
        }
        uint8_t reg = I2C_REG_IDENTITY;
        uint8_t raw[I2C_IDENTITY_SIZE] = {0};
        bool matched = false;
        for (uint8_t attempt = 0U; attempt < 2U; attempt++) {
            memset(raw, 0, sizeof(raw));
            esp_err_t err = i2c_master_transmit(dev, &reg, 1U, 50);
            if (err != ESP_OK) {
                /* NACK means no device at this address — skip retry */
                if (attempt == 0U && err == ESP_ERR_TIMEOUT) {
                    vTaskDelay(pdMS_TO_TICKS(5));
                    continue;
                }
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(I2C_SELECT_SETTLE_MS));
            err = i2c_master_receive(dev, raw, sizeof(raw), 100);
            vTaskDelay(pdMS_TO_TICKS(1));

            i2c_identity_t id;
            if (err == ESP_OK && i2c_identity_decode(raw, &id)) {
                matched = true;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        (void)i2c_master_bus_rm_device(dev);

        if (matched) {
            if (out_addrs != NULL && found < max_addrs) {
                out_addrs[found] = addr;
            }
            found++;
        }
    }
    xSemaphoreGive(s_i2c_mutex);
    return found;
}

esp_err_t i2c_master_mgr_read_identity(uint8_t addr, i2c_identity_t *out_id)
{
    if (out_id == NULL || s_i2c_mutex == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t raw[I2C_IDENTITY_SIZE] = {0};
    esp_err_t last_err = ESP_FAIL;

    for (uint8_t attempt = 0U; attempt < I2C_MAX_RETRIES; attempt++) {
        memset(raw, 0, sizeof(raw));
        xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
        last_err = read_register_locked(addr, I2C_REG_IDENTITY, raw, sizeof(raw));
        xSemaphoreGive(s_i2c_mutex);

        if (last_err == ESP_OK) {
            if (i2c_identity_decode(raw, out_id)) {
                return ESP_OK;
            }
            ESP_LOGW(TAG, "Identity(0x%02X) try %u raw: %02X %02X %02X %02X %02X %02X %02X %02X",
                     addr, (unsigned)(attempt + 1U),
                     raw[0], raw[1], raw[2], raw[3], raw[4], raw[5], raw[6], raw[7]);
            last_err = ESP_ERR_INVALID_CRC;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return last_err;
}

esp_err_t i2c_master_mgr_read_status(uint8_t addr, uint8_t out_status[I2C_STATUS_SIZE])
{
    if (out_status == NULL || s_i2c_mutex == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
    esp_err_t err = read_register_locked(addr, I2C_REG_STATUS, out_status, I2C_STATUS_SIZE);
    xSemaphoreGive(s_i2c_mutex);
    return err;
}

esp_err_t i2c_master_mgr_read_event(uint8_t addr, i2c_rsp_frame_t *out_evt)
{
    if (out_evt == NULL || s_i2c_mutex == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t raw[I2C_MAILBOX_READ_SIZE] = {0};
    xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
    esp_err_t err = read_register_locked(addr, I2C_REG_EVT_MAILBOX, raw, sizeof(raw));
    xSemaphoreGive(s_i2c_mutex);

    if (err != ESP_OK) {
        return err;
    }
    return i2c_decode_rsp(raw, sizeof(raw), out_evt) ? ESP_OK : ESP_ERR_INVALID_CRC;
}

esp_err_t i2c_master_mgr_transact(uint8_t addr,
                                  uint8_t cmd,
                                  const uint8_t *payload,
                                  uint8_t len,
                                  uint32_t timeout_ms,
                                  i2c_rsp_frame_t *out_rsp,
                                  uint8_t *out_retries_used)
{
    if (s_i2c_mutex == NULL || out_rsp == NULL || len > I2C_MAX_PAYLOAD) {
        return ESP_ERR_INVALID_ARG;
    }
    if (len > 0U && payload == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t seq = ++s_next_seq;
    if (seq == 0U) {
        seq = ++s_next_seq;
    }

    i2c_cmd_frame_t frame = {
        .seq = seq,
        .cmd = cmd,
        .len = len,
    };
    if (len > 0U) {
        memcpy(frame.payload, payload, len);
    }

    uint8_t wire[1U + I2C_MAX_CMD_FRAME_SIZE];
    wire[0] = I2C_REG_CMD_MAILBOX;
    size_t flen = i2c_encode_cmd(&frame, &wire[1], sizeof(wire) - 1U);
    if (flen == 0U) {
        return ESP_ERR_INVALID_SIZE;
    }

    esp_err_t last_err = ESP_FAIL;
    uint8_t retries_used = 0U;

    xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);

    for (uint8_t attempt = 0U; attempt < I2C_MAX_RETRIES; attempt++) {
        retries_used = attempt;

        i2c_master_dev_handle_t dev = NULL;
        last_err = get_or_add_dev(addr, &dev);
        if (last_err != ESP_OK) {
            break;
        }

        /* Phase 1: Write [0x10 | CMD_FRAME] */
        last_err = i2c_master_transmit(dev, wire, 1U + flen, 80);
        if (last_err != ESP_OK) {
            if (last_err == ESP_ERR_TIMEOUT) {
                (void)bus_recovery_locked();
            }
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }

        /* Wait for IRQ LOW (up to 20 ms) or poll Status Register 0x01 until READY/ERR */
        int64_t deadline_us = esp_timer_get_time() + ((int64_t)timeout_ms * 1000LL);
        bool ready = false;
        esp_err_t last_st_err = ESP_FAIL;
        uint8_t last_st[I2C_STATUS_SIZE] = {0};

        for (uint32_t w = 0U; w < I2C_IRQ_WAIT_MS; w++) {
            vTaskDelay(pdMS_TO_TICKS(1));
            if (gpio_get_level(CONFIG_GW_PIN_IRQ) == 0) {
                /* Verify target slave itself is READY/ERR (guard against shared IRQ from other node) */
                last_st_err = read_register_locked(addr, I2C_REG_STATUS, last_st, sizeof(last_st));
                if (last_st_err == ESP_OK &&
                    (last_st[0] == I2C_SLAVE_STATE_READY || last_st[0] == I2C_SLAVE_STATE_ERR)) {
                    ready = true;
                    break;
                }
            }
        }

        while (!ready && esp_timer_get_time() < deadline_us) {
            last_st_err = read_register_locked(addr, I2C_REG_STATUS, last_st, sizeof(last_st));
            if (last_st_err == ESP_OK) {
                if (last_st[0] == I2C_SLAVE_STATE_READY || last_st[0] == I2C_SLAVE_STATE_ERR) {
                    ready = true;
                    break;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(I2C_POLL_INTERVAL_MS));
        }

        if (!ready) {
            last_err = ESP_ERR_TIMEOUT;
            (void)bus_recovery_locked();
            /* Keep bus quiet >150ms so Slave idle-watchdog flushes & resets its FSM before retry */
            vTaskDelay(pdMS_TO_TICKS(170));
            continue;
        }

        /* Phase 2: Read fixed 32B Response Mailbox (0x20) */
        uint8_t raw_rsp[I2C_MAILBOX_READ_SIZE] = {0};
        last_err = read_register_locked(addr, I2C_REG_RSP_MAILBOX, raw_rsp, sizeof(raw_rsp));
        if (last_err != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(170));
            continue;
        }

        i2c_rsp_frame_t rsp;
        if (!decode_rsp_with_resync(raw_rsp, sizeof(raw_rsp), seq, &rsp)) {
            last_err = ESP_ERR_INVALID_CRC;
            vTaskDelay(pdMS_TO_TICKS(170));
            continue;
        }

        /* Retry transient CRC/BUSY NACKs; return immediately for valid ACK or app NACK */
        if (rsp.cmd == I2C_RSP_NACK &&
            (rsp.status == I2C_ERR_CRC || rsp.status == I2C_ERR_BUSY)) {
            last_err = (rsp.status == I2C_ERR_CRC) ? ESP_ERR_INVALID_CRC : ESP_ERR_INVALID_STATE;
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }

        *out_rsp = rsp;
        last_err = ESP_OK;
        break;
    }

    xSemaphoreGive(s_i2c_mutex);

    if (out_retries_used != NULL) {
        *out_retries_used = retries_used;
    }
    return last_err;
}
