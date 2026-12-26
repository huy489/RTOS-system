#include <string.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "i2c_slave_mgr.h"
#include "rfid_worker.h"
#include "sdkconfig.h"

static const char *TAG = "RFID_WORKER";
static const uint8_t DEFAULT_KEY_A[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static rc522_handle_t s_rc522 = NULL;
static QueueHandle_t s_cmd_queue = NULL;
static SemaphoreHandle_t s_cfg_mutex = NULL;
static TaskHandle_t s_task_handle = NULL;
static node_rfid_cfg_t s_cfg = {
    .work_mode = NODE_MODE_ANSWER,
    .rx_gain = 4U,
    .buzzer_enabled = false,
    .inv_running = false,
};

static uint8_t map_rc522_err(rc522_status_t st)
{
    switch (st) {
    case RC522_OK:                  return I2C_ERR_NONE;
    case RC522_ERR_NO_TAG:          return I2C_ERR_NO_TAG;
    case RC522_ERR_AUTH_FAIL:       return I2C_ERR_AUTH_FAIL;
    case RC522_ERR_PROTECTED_BLOCK: return I2C_ERR_PROTECTED_BLOCK;
    case RC522_ERR_INVALID_ARG:     return I2C_ERR_INVALID_LEN;
    default:                        return I2C_ERR_EXEC_FAIL;
    }
}

static void buzzer_beep_if_enabled(void)
{
    bool enabled = false;
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    enabled = s_cfg.buzzer_enabled;
    xSemaphoreGive(s_cfg_mutex);

    if (!enabled) {
        return;
    }
    gpio_set_level(CONFIG_NODE_PIN_BUZZER, 1);
    vTaskDelay(pdMS_TO_TICKS(60));
    gpio_set_level(CONFIG_NODE_PIN_BUZZER, 0);
}

static void fill_cfg_bytes(uint8_t out3[3])
{
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    out3[0] = s_cfg.work_mode;
    out3[1] = s_cfg.rx_gain;
    out3[2] = s_cfg.buzzer_enabled ? 1U : 0U;
    xSemaphoreGive(s_cfg_mutex);
}

static void handle_job(const rfid_job_t *job)
{
    i2c_rsp_frame_t rsp = {
        .seq = job->seq,
        .cmd = I2C_RSP_ACK,
        .status = I2C_ERR_NONE,
        .len = 0U,
    };

    switch (job->cmd) {
    case I2C_CMD_PING:
        rsp.len = 1U;
        rsp.data[0] = 0xAAU;
        break;

    case I2C_CMD_RFID_GET_CFG:
        rsp.len = 3U;
        fill_cfg_bytes(rsp.data);
        break;

    case I2C_CMD_RFID_SET_CFG:
        if (job->len != 3U) {
            rsp.cmd = I2C_RSP_NACK;
            rsp.status = I2C_ERR_INVALID_LEN;
            break;
        }
        /* State Preservation: only update fields != NODE_CFG_UNCHANGED (0xFF) */
        xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
        if (job->payload[0] != NODE_CFG_UNCHANGED) {
            s_cfg.work_mode = (job->payload[0] == NODE_MODE_ACTIVE) ? NODE_MODE_ACTIVE : NODE_MODE_ANSWER;
            if (s_cfg.work_mode == NODE_MODE_ANSWER) {
                s_cfg.inv_running = false;
            }
        }
        if (job->payload[1] != NODE_CFG_UNCHANGED && job->payload[1] <= 7U) {
            s_cfg.rx_gain = job->payload[1];
            if (s_rc522 != NULL) {
                (void)rc522_set_rx_gain(s_rc522, s_cfg.rx_gain);
            }
        }
        if (job->payload[2] != NODE_CFG_UNCHANGED) {
            s_cfg.buzzer_enabled = (job->payload[2] != 0U);
        }
        xSemaphoreGive(s_cfg_mutex);
        rsp.len = 3U;
        fill_cfg_bytes(rsp.data);
        break;

    case I2C_CMD_RFID_INV_START:
        xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
        s_cfg.work_mode = NODE_MODE_ACTIVE;
        s_cfg.inv_running = true;
        xSemaphoreGive(s_cfg_mutex);
        break;

    case I2C_CMD_RFID_INV_STOP:
        xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
        s_cfg.inv_running = false;
        xSemaphoreGive(s_cfg_mutex);
        break;

    case I2C_CMD_RFID_READ_UID: {
        if (s_rc522 == NULL) {
            rsp.cmd = I2C_RSP_NACK;
            rsp.status = I2C_ERR_EXEC_FAIL;
            break;
        }
        uint8_t uid4[4] = {0};
        rc522_status_t st = rc522_read_uid(s_rc522, uid4, NULL);
        (void)rc522_picc_halt_a(s_rc522);
        (void)rc522_stop_crypto1(s_rc522);
        if (st == RC522_OK) {
            rsp.len = 5U;
            rsp.data[0] = 4U;
            memcpy(&rsp.data[1], uid4, 4U);
            buzzer_beep_if_enabled();
        } else {
            rsp.cmd = I2C_RSP_NACK;
            rsp.status = map_rc522_err(st);
        }
        break;
    }

    case I2C_CMD_RFID_READ_BLK: {
        if (job->len != 1U || s_rc522 == NULL) {
            rsp.cmd = I2C_RSP_NACK;
            rsp.status = (s_rc522 == NULL) ? I2C_ERR_EXEC_FAIL : I2C_ERR_INVALID_LEN;
            break;
        }
        uint8_t data16[16] = {0};
        rc522_status_t st = rc522_mifare_read_block(s_rc522, job->payload[0], DEFAULT_KEY_A, data16);
        if (st == RC522_OK) {
            rsp.len = 16U;
            memcpy(rsp.data, data16, 16U);
            buzzer_beep_if_enabled();
        } else {
            rsp.cmd = I2C_RSP_NACK;
            rsp.status = map_rc522_err(st);
        }
        break;
    }

    case I2C_CMD_RFID_WRITE_BLK: {
        if (job->len != 17U || s_rc522 == NULL) {
            rsp.cmd = I2C_RSP_NACK;
            rsp.status = (s_rc522 == NULL) ? I2C_ERR_EXEC_FAIL : I2C_ERR_INVALID_LEN;
            break;
        }
        rc522_status_t st = rc522_mifare_write_block(s_rc522, job->payload[0], DEFAULT_KEY_A, &job->payload[1]);
        if (st == RC522_OK) {
            buzzer_beep_if_enabled();
        } else {
            rsp.cmd = I2C_RSP_NACK;
            rsp.status = map_rc522_err(st);
        }
        break;
    }

    default:
        rsp.cmd = I2C_RSP_NACK;
        rsp.status = I2C_ERR_UNKNOWN_CMD;
        break;
    }

    if (job->reply_queue != NULL) {
        (void)xQueueSend(job->reply_queue, &rsp, pdMS_TO_TICKS(50));
    } else {
        i2c_slave_mgr_submit_rsp(&rsp);
    }
}

static void rfid_worker_task(void *arg)
{
    (void)arg;
    rfid_job_t job;
    while (1) {
        if (xQueueReceive(s_cmd_queue, &job, pdMS_TO_TICKS(150)) == pdTRUE) {
            handle_job(&job);
            continue;
        }

        /* Active Mode continuous inventory scanning */
        bool active_scan = false;
        xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
        active_scan = (s_cfg.work_mode == NODE_MODE_ACTIVE && s_cfg.inv_running);
        xSemaphoreGive(s_cfg_mutex);

        if (active_scan && s_rc522 != NULL) {
            uint8_t uid4[4] = {0};
            if (rc522_read_uid(s_rc522, uid4, NULL) == RC522_OK) {
                (void)rc522_picc_halt_a(s_rc522);
                (void)rc522_stop_crypto1(s_rc522);
                buzzer_beep_if_enabled();
                ESP_LOGI(TAG, "TAG:%04X:UID=%02X%02X%02X%02X",
                         CONFIG_NODE_DID, uid4[0], uid4[1], uid4[2], uid4[3]);
                i2c_slave_mgr_post_tag_event(uid4, 4U);
                vTaskDelay(pdMS_TO_TICKS(300));
            }
        }
    }
}

esp_err_t rfid_worker_start(rc522_handle_t rc522)
{
    s_rc522 = rc522;
    gpio_config_t buzz_cfg = {
        .pin_bit_mask = (1ULL << CONFIG_NODE_PIN_BUZZER),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&buzz_cfg);
    gpio_set_level(CONFIG_NODE_PIN_BUZZER, 0);

    s_cfg_mutex = xSemaphoreCreateMutex();
    s_cmd_queue = xQueueCreate(8, sizeof(rfid_job_t));
    if (s_cfg_mutex == NULL || s_cmd_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    BaseType_t ok = xTaskCreate(rfid_worker_task, "rfid_worker",
                                TASK_STACK_RFID_WORKER, NULL,
                                TASK_PRIO_RFID_WORKER, &s_task_handle);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

bool rfid_worker_submit_job(const rfid_job_t *job, TickType_t wait_ticks)
{
    if (s_cmd_queue == NULL || job == NULL) {
        return false;
    }
    return (xQueueSend(s_cmd_queue, job, wait_ticks) == pdTRUE);
}

void rfid_worker_get_cfg(node_rfid_cfg_t *out_cfg)
{
    if (out_cfg == NULL || s_cfg_mutex == NULL) {
        return;
    }
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    *out_cfg = s_cfg;
    xSemaphoreGive(s_cfg_mutex);
}

TaskHandle_t rfid_worker_get_task_handle(void)
{
    return s_task_handle;
}
