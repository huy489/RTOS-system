#include <string.h>
#include "circular_buffer.h"
#include "driver/gpio.h"
#include "driver/i2c_slave.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "i2c_slave_mgr.h"
#include "node_config.h"
#include "rfid_worker.h"
#include "sdkconfig.h"

static const char *TAG = "I2C_SLAVE_MGR";

static i2c_slave_dev_handle_t s_slave = NULL;
static TaskHandle_t s_i2c_task = NULL;
static SemaphoreHandle_t s_mb_mutex = NULL;

static cbuf_t s_rx_cbuf;
static cbuf_t s_tx_cbuf;
static uint8_t s_rx_raw[I2C_MAILBOX_READ_SIZE];

static uint8_t s_identity_reg[I2C_IDENTITY_SIZE];
static uint8_t s_status_reg[I2C_STATUS_SIZE];
static uint8_t s_rsp_mailbox[I2C_MAILBOX_READ_SIZE];
static uint8_t s_evt_mailbox[I2C_MAILBOX_READ_SIZE];
static bool s_rsp_pending = false;
static bool s_evt_pending = false;
static uint8_t s_evt_seq = 0;

static void update_irq_line(void)
{
    bool assert_low = (s_rsp_pending || s_evt_pending);
    gpio_set_level(CONFIG_NODE_PIN_IRQ, assert_low ? 0 : 1);
}

static bool IRAM_ATTR on_i2c_recv_done(i2c_slave_dev_handle_t channel,
                                       const i2c_slave_rx_done_event_data_t *edata,
                                       void *user_data)
{
    (void)channel;
    (void)user_data;
    BaseType_t hp_woken = pdFALSE;
    if (edata != NULL && edata->buffer != NULL) {
        const uint8_t *rx = edata->buffer;
        if (rx[0] != 0xFFU) {
            size_t push_len = 1U;
            if (rx[0] == I2C_REG_CMD_MAILBOX && rx[1] == I2C_SOF_CMD && rx[4] <= I2C_MAX_PAYLOAD) {
                push_len = 1U + I2C_CMD_OVERHEAD + (size_t)rx[4];
            }
            (void)cbuf_push_buf_isr(&s_rx_cbuf, rx, push_len);
        }
    }
    if (s_i2c_task != NULL) {
        vTaskNotifyGiveFromISR(s_i2c_task, &hp_woken);
    }
    return (hp_woken == pdTRUE);
}

static esp_err_t init_slave_device(void)
{
    i2c_slave_config_t slv_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = CONFIG_NODE_PIN_I2C_SDA,
        .scl_io_num = CONFIG_NODE_PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .send_buf_depth = 40,
        .slave_addr = CONFIG_NODE_I2C_ADDR,
        .addr_bit_len = I2C_ADDR_BIT_LEN_7,
    };
    esp_err_t err = i2c_new_slave_device(&slv_cfg, &s_slave);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_slave_device failed: %s", esp_err_to_name(err));
        s_slave = NULL;
        return err;
    }

    i2c_slave_event_callbacks_t cbs = {
        .on_recv_done = on_i2c_recv_done,
    };
    err = i2c_slave_register_event_callbacks(s_slave, &cbs, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_slave_register_event_callbacks failed: %s", esp_err_to_name(err));
        (void)i2c_del_slave_device(s_slave);
        s_slave = NULL;
        return err;
    }
    return ESP_OK;
}

static void preload_tx_mailbox(const uint8_t *buf, size_t len)
{
    cbuf_reset(&s_tx_cbuf);
    (void)cbuf_push_buf_isr(&s_tx_cbuf, buf, len);
    if (s_slave == NULL) {
        return;
    }

    /* Short timeout so unconnected bus during Phase 1 never blocks */
    esp_err_t err = i2c_slave_transmit(s_slave, buf, (int)len, 20);
    if (err != ESP_OK) {
        /* Self-recovery: flush stale/desynced tx_ring_buf by recreating slave device */
        ESP_LOGW(TAG, "TX ringbuffer error (%s) — resetting I2C slave to resync",
                 esp_err_to_name(err));
        (void)i2c_del_slave_device(s_slave);
        s_slave = NULL;
        if (init_slave_device() == ESP_OK) {
            memset(s_rx_raw, 0xFF, sizeof(s_rx_raw));
            (void)i2c_slave_receive(s_slave, s_rx_raw, sizeof(s_rx_raw));
            (void)i2c_slave_transmit(s_slave, buf, (int)len, 20);
        }
    }
}

static void process_rx_frame(const uint8_t *buf, size_t len)
{
    if (len == 0U) {
        return;
    }
    uint8_t reg = buf[0];

    if (reg == I2C_REG_IDENTITY || reg == I2C_REG_STATUS ||
        reg == I2C_REG_RSP_MAILBOX || reg == I2C_REG_EVT_MAILBOX) {
        uint8_t tx_tmp[I2C_MAILBOX_READ_SIZE] = {0};
        size_t tx_len = 0;

        xSemaphoreTake(s_mb_mutex, portMAX_DELAY);
        if (reg == I2C_REG_IDENTITY) {
            memcpy(tx_tmp, s_identity_reg, I2C_IDENTITY_SIZE);
            tx_len = I2C_IDENTITY_SIZE;
        } else if (reg == I2C_REG_STATUS) {
            memcpy(tx_tmp, s_status_reg, I2C_STATUS_SIZE);
            tx_len = I2C_STATUS_SIZE;
        } else if (reg == I2C_REG_RSP_MAILBOX) {
            memcpy(tx_tmp, s_rsp_mailbox, I2C_MAILBOX_READ_SIZE);
            tx_len = I2C_MAILBOX_READ_SIZE;
            s_rsp_pending = false;
            if (s_status_reg[0] == I2C_SLAVE_STATE_READY || s_status_reg[0] == I2C_SLAVE_STATE_ERR) {
                s_status_reg[0] = I2C_SLAVE_STATE_IDLE;
            }
            update_irq_line();
        } else {
            memcpy(tx_tmp, s_evt_mailbox, I2C_MAILBOX_READ_SIZE);
            tx_len = I2C_MAILBOX_READ_SIZE;
            s_evt_pending = false;
            s_status_reg[1] = 0U;
            update_irq_line();
        }
        xSemaphoreGive(s_mb_mutex);
        preload_tx_mailbox(tx_tmp, tx_len);
        return;
    }

    if (reg == I2C_REG_CMD_MAILBOX && len > 1U) {
        i2c_cmd_frame_t cmd;
        if (!i2c_decode_cmd(&buf[1], len - 1U, &cmd)) {
            i2c_rsp_frame_t nack = {
                .seq = (len > 2U) ? buf[2] : 0U,
                .cmd = I2C_RSP_NACK,
                .status = I2C_ERR_CRC,
                .len = 0U,
            };
            ESP_LOGW(TAG, "CRC/SOF error on CMD mailbox (len=%u)", (unsigned)len);
            i2c_slave_mgr_submit_rsp(&nack);
            return;
        }

        xSemaphoreTake(s_mb_mutex, portMAX_DELAY);
        s_status_reg[0] = I2C_SLAVE_STATE_BUSY;
        xSemaphoreGive(s_mb_mutex);

        rfid_job_t job = {
            .seq = cmd.seq,
            .cmd = cmd.cmd,
            .len = cmd.len,
            .reply_queue = NULL,
        };
        if (cmd.len > 0U) {
            memcpy(job.payload, cmd.payload, cmd.len);
        }
        if (!rfid_worker_submit_job(&job, pdMS_TO_TICKS(20))) {
            i2c_rsp_frame_t busy = {
                .seq = cmd.seq,
                .cmd = I2C_RSP_NACK,
                .status = I2C_ERR_BUSY,
                .len = 0U,
            };
            i2c_slave_mgr_submit_rsp(&busy);
        }
    }
}

static void i2c_slave_task(void *arg)
{
    (void)arg;
    uint8_t frame[I2C_MAILBOX_READ_SIZE + 4U];
    bool had_activity = false;
    if (s_slave != NULL) {
        memset(s_rx_raw, 0xFF, sizeof(s_rx_raw));
        (void)i2c_slave_receive(s_slave, s_rx_raw, sizeof(s_rx_raw));
    }
    while (1) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(150)) == 0U) {
            /* Idle watchdog: if bus was active and stalled >150ms, reset Slave FSM */
            if (had_activity && s_slave != NULL) {
                (void)i2c_del_slave_device(s_slave);
                s_slave = NULL;
                if (init_slave_device() == ESP_OK) {
                    memset(s_rx_raw, 0xFF, sizeof(s_rx_raw));
                    (void)i2c_slave_receive(s_slave, s_rx_raw, sizeof(s_rx_raw));
                }
                had_activity = false;
            }
            continue;
        }
        had_activity = true;

        /* Re-arm RX immediately BEFORE processing to close the RX-disabled race window */
        if (s_slave != NULL) {
            memset(s_rx_raw, 0xFF, sizeof(s_rx_raw));
            (void)i2c_slave_receive(s_slave, s_rx_raw, sizeof(s_rx_raw));
        }

        size_t n = cbuf_pop_buf(&s_rx_cbuf, frame, sizeof(frame));
        if (n > 0U) {
            process_rx_frame(frame, n);
        }
    }
}

void i2c_slave_mgr_submit_rsp(const i2c_rsp_frame_t *rsp)
{
    if (rsp == NULL || s_mb_mutex == NULL) {
        return;
    }
    xSemaphoreTake(s_mb_mutex, portMAX_DELAY);
    memset(s_rsp_mailbox, 0, sizeof(s_rsp_mailbox));
    (void)i2c_encode_rsp(rsp, s_rsp_mailbox, sizeof(s_rsp_mailbox));
    s_status_reg[0] = (rsp->cmd == I2C_RSP_NACK) ? I2C_SLAVE_STATE_ERR : I2C_SLAVE_STATE_READY;
    s_status_reg[2] = rsp->status;
    s_rsp_pending = true;
    update_irq_line();
    xSemaphoreGive(s_mb_mutex);
}

void i2c_slave_mgr_post_tag_event(const uint8_t *uid, uint8_t uid_len)
{
    if (uid == NULL || uid_len == 0U || uid_len > (I2C_MAX_PAYLOAD - 1U) || s_mb_mutex == NULL) {
        return;
    }
    i2c_rsp_frame_t evt = {
        .seq = ++s_evt_seq,
        .cmd = I2C_EVT_TAG_REPORT,
        .status = I2C_ERR_NONE,
        .len = (uint8_t)(1U + uid_len),
    };
    evt.data[0] = uid_len;
    memcpy(&evt.data[1], uid, uid_len);

    xSemaphoreTake(s_mb_mutex, portMAX_DELAY);
    memset(s_evt_mailbox, 0, sizeof(s_evt_mailbox));
    (void)i2c_encode_rsp(&evt, s_evt_mailbox, sizeof(s_evt_mailbox));
    s_status_reg[1] = 1U;
    s_evt_pending = true;
    update_irq_line();
    xSemaphoreGive(s_mb_mutex);
}

bool i2c_slave_mgr_test_loopback(void)
{
    i2c_cmd_frame_t ping = { .seq = 0x55U, .cmd = I2C_CMD_PING, .len = 0U };
    uint8_t wire[1 + I2C_MAX_CMD_FRAME_SIZE];
    wire[0] = I2C_REG_CMD_MAILBOX;
    size_t flen = i2c_encode_cmd(&ping, &wire[1], sizeof(wire) - 1U);
    if (flen == 0U) {
        return false;
    }

    xSemaphoreTake(s_mb_mutex, portMAX_DELAY);
    s_rsp_pending = false;
    memset(s_rsp_mailbox, 0, sizeof(s_rsp_mailbox));
    xSemaphoreGive(s_mb_mutex);

    (void)cbuf_push_buf_isr(&s_rx_cbuf, wire, 1U + flen);
    xTaskNotifyGive(s_i2c_task);

    for (int i = 0; i < 30; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
        bool ready = false;
        uint8_t raw[I2C_MAILBOX_READ_SIZE];
        xSemaphoreTake(s_mb_mutex, portMAX_DELAY);
        ready = s_rsp_pending;
        if (ready) {
            memcpy(raw, s_rsp_mailbox, sizeof(raw));
            s_rsp_pending = false;
            s_status_reg[0] = I2C_SLAVE_STATE_IDLE;
            update_irq_line();
        }
        xSemaphoreGive(s_mb_mutex);

        if (ready) {
            i2c_rsp_frame_t rsp;
            return i2c_decode_rsp(raw, sizeof(raw), &rsp) &&
                   rsp.seq == 0x55U && rsp.cmd == I2C_RSP_ACK &&
                   rsp.len == 1U && rsp.data[0] == 0xAAU;
        }
    }
    return false;
}

uint32_t i2c_slave_mgr_get_rx_overflow(void)
{
    return cbuf_get_overflow_count(&s_rx_cbuf);
}

TaskHandle_t i2c_slave_mgr_get_task_handle(void)
{
    return s_i2c_task;
}

esp_err_t i2c_slave_mgr_start(void)
{
    cbuf_init(&s_rx_cbuf);
    cbuf_init(&s_tx_cbuf);
    s_mb_mutex = xSemaphoreCreateMutex();
    if (s_mb_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    i2c_identity_t id = {
        .vid = CONFIG_NODE_VID,
        .did = CONFIG_NODE_DID,
        .device_type = I2C_DEV_TYPE_RC522,
        .fw_ver = I2C_FW_VER_V1_0,
        .capabilities = (I2C_CAP_ACTIVE_MODE | I2C_CAP_MIFARE_RW),
    };
    i2c_identity_encode(&id, s_identity_reg);
    memset(s_status_reg, 0, sizeof(s_status_reg));
    s_status_reg[0] = I2C_SLAVE_STATE_IDLE;

    gpio_config_t irq_cfg = {
        .pin_bit_mask = (1ULL << CONFIG_NODE_PIN_IRQ),
        .mode = GPIO_MODE_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&irq_cfg);
    gpio_set_level(CONFIG_NODE_PIN_IRQ, 1);

    esp_err_t err = init_slave_device();
    if (err != ESP_OK) {
        return err;
    }

    /* Pin to Core 0 (same core as I2C ISR) to prevent dual-core race in ESP-IDF v5.5
     * s_i2c_handle_complete(): on_recv_done + xSemaphoreGiveFromISR run BEFORE
     * i2c_ll_disable_intr_mask(RX_EVENT_INTR), which otherwise wipes out i2c_slave_receive() on Core 1. */
    BaseType_t ok = xTaskCreatePinnedToCore(i2c_slave_task, "i2c_slave",
                                            TASK_STACK_I2C_SLAVE, NULL,
                                            TASK_PRIO_I2C_SLAVE, &s_i2c_task, 0);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "I2C Slave v1 ready @ 0x%02X (SDA=%d, SCL=%d, IRQ=%d)",
             CONFIG_NODE_I2C_ADDR, CONFIG_NODE_PIN_I2C_SDA,
             CONFIG_NODE_PIN_I2C_SCL, CONFIG_NODE_PIN_IRQ);
    return ESP_OK;
}
