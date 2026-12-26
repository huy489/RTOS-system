#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "ble_gatt_mgr.h"
#include "dev_registry.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "gw_config.h"
#include "gw_orchestrator.h"
#include "i2c_master_mgr.h"
#include "i2c_proto.h"
#include "sdkconfig.h"
#include "uart_cli.h"

static const char *TAG = "GW_ORCH";

#define GW_CMD_QUEUE_DEPTH      16U
#define GW_RSP_QUEUE_DEPTH      16U
#define GW_TIMEOUT_CFG_MS       500U
#define GW_TIMEOUT_RFID_MS      1200U
#define GW_CFG_UNCHANGED        0xFFU
#define GW_IRQ_POLL_FALLBACK_MS 100U
#define GW_IRQ_MAX_PASSES       4U

typedef struct {
    bool valid;
    bool has_uid;
    uint16_t did;
    uint16_t filter_sec;     /* 0 = continuous Active Stream, 1..300 = fixed cooldown (s) */
    uint8_t uid_len;
    uint8_t uid[10];
    int64_t last_ts_us;
} uid_debounce_entry_t;

static QueueHandle_t s_cmd_queue = NULL;
static QueueHandle_t s_rsp_queue = NULL;
static TaskHandle_t s_i2c_task_handle = NULL;
static TaskHandle_t s_irq_task_handle = NULL;
static uid_debounce_entry_t s_debounce[GW_MAX_NODES];
static portMUX_TYPE s_filter_mux = portMUX_INITIALIZER_UNLOCKED;

static void format_hex(const uint8_t *in, size_t len, char *out, size_t out_cap)
{
    size_t pos = 0U;
    for (size_t i = 0U; i < len && (pos + 2U) < out_cap; i++) {
        pos += (size_t)snprintf(&out[pos], out_cap - pos, "%02X", in[i]);
    }
    if (out_cap > 0U) {
        out[pos] = '\0';
    }
}

static void set_node_filter_sec(uint16_t did, uint16_t sec)
{
    portENTER_CRITICAL(&s_filter_mux);
    int free_idx = -1;
    int found_idx = -1;
    for (int i = 0; i < (int)GW_MAX_NODES; i++) {
        if (s_debounce[i].valid && s_debounce[i].did == did) {
            found_idx = i;
            break;
        }
        if (!s_debounce[i].valid && free_idx < 0) {
            free_idx = i;
        }
    }
    int idx = (found_idx >= 0) ? found_idx : free_idx;
    if (idx >= 0) {
        s_debounce[idx].valid = true;
        s_debounce[idx].did = did;
        s_debounce[idx].filter_sec = sec;
        s_debounce[idx].has_uid = false;
        s_debounce[idx].uid_len = 0U;
        s_debounce[idx].last_ts_us = 0;
    }
    portEXIT_CRITICAL(&s_filter_mux);
}

static uint16_t get_node_filter_sec(uint16_t did)
{
    uint16_t sec = 0U;
    portENTER_CRITICAL(&s_filter_mux);
    for (int i = 0; i < (int)GW_MAX_NODES; i++) {
        if (s_debounce[i].valid && s_debounce[i].did == did) {
            sec = s_debounce[i].filter_sec;
            break;
        }
    }
    portEXIT_CRITICAL(&s_filter_mux);
    return sec;
}

static bool is_duplicate_uid(uint16_t did, const uint8_t *uid, uint8_t uid_len, int64_t now_us)
{
    bool suppress = false;
    portENTER_CRITICAL(&s_filter_mux);
    int free_idx = -1;
    int found_idx = -1;
    for (int i = 0; i < (int)GW_MAX_NODES; i++) {
        if (s_debounce[i].valid && s_debounce[i].did == did) {
            found_idx = i;
            break;
        }
        if (!s_debounce[i].valid && free_idx < 0) {
            free_idx = i;
        }
    }
    int idx = (found_idx >= 0) ? found_idx : free_idx;
    if (idx >= 0) {
        if (!s_debounce[idx].valid) {
            s_debounce[idx].valid = true;
            s_debounce[idx].did = did;
            s_debounce[idx].filter_sec = 0U;
            s_debounce[idx].has_uid = false;
        }
        uint16_t fsec = s_debounce[idx].filter_sec;
        bool same = s_debounce[idx].has_uid &&
                    (s_debounce[idx].uid_len == uid_len) &&
                    (memcmp(s_debounce[idx].uid, uid, uid_len) == 0);
        int64_t delta = now_us - s_debounce[idx].last_ts_us;
        if (fsec > 0U && same && delta < ((int64_t)fsec * 1000000LL)) {
            /* Fixed cooldown (Kieu A) + Last-UID (Kieu 1): suppress WITHOUT updating last_ts_us */
            suppress = true;
        } else {
            s_debounce[idx].has_uid = true;
            s_debounce[idx].uid_len = uid_len;
            memcpy(s_debounce[idx].uid, uid, uid_len);
            s_debounce[idx].last_ts_us = now_us;
        }
    }
    portEXIT_CRITICAL(&s_filter_mux);
    return suppress;
}

static void probe_all_registered_nodes(void)
{
    dev_node_t nodes[GW_MAX_NODES];
    size_t count = dev_registry_list(nodes, GW_MAX_NODES);
    for (size_t i = 0U; i < count; i++) {
        i2c_identity_t id;
        bool alive = (i2c_master_mgr_read_identity(nodes[i].i2c_addr, &id) == ESP_OK &&
                      id.vid == nodes[i].vid && id.did == nodes[i].did);
        dev_registry_set_online(nodes[i].did, alive);
        ESP_LOGI(TAG, "Boot probe NODE:%04X:VID=%04X:ADDR=%02X:%s",
                 nodes[i].did, nodes[i].vid, nodes[i].i2c_addr,
                 alive ? "ONLINE" : "OFFLINE");
    }
}

static void push_fmt(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void push_fmt(const char *fmt, ...)
{
    char msg[GW_RSP_MSG_MAX];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    (void)gw_orchestrator_push_rsp(msg, pdMS_TO_TICKS(50));
}

static void handle_node_cmd(const gw_parsed_cmd_t *cmd)
{
    dev_node_t node;
    if (!dev_registry_find_by_did(cmd->did, &node)) {
        push_fmt("ERR:UNKNOWN_DID");
        return;
    }

    i2c_rsp_frame_t rsp;
    uint8_t retries = 0U;
    esp_err_t err = ESP_FAIL;

    switch (cmd->type) {
    case GW_CMD_PING:
        err = i2c_master_mgr_transact(node.i2c_addr, I2C_CMD_PING, NULL, 0U,
                                      GW_TIMEOUT_CFG_MS, &rsp, &retries);
        if (err != ESP_OK) {
            dev_registry_set_online(node.did, false);
            push_fmt("ERR:NODE_OFFLINE");
            return;
        }
        dev_registry_set_online(node.did, true);
        if (rsp.cmd == I2C_RSP_ACK) {
            push_fmt("OK:%04X:PONG:R=%u", node.did, retries);
        } else {
            push_fmt("ERR:%s", i2c_err_str(rsp.status));
        }
        break;

    case GW_CMD_GET_CFG:
        err = i2c_master_mgr_transact(node.i2c_addr, I2C_CMD_RFID_GET_CFG, NULL, 0U,
                                      GW_TIMEOUT_CFG_MS, &rsp, &retries);
        if (err != ESP_OK) {
            dev_registry_set_online(node.did, false);
            push_fmt("ERR:NODE_OFFLINE");
            return;
        }
        dev_registry_set_online(node.did, true);
        if (rsp.cmd == I2C_RSP_ACK && rsp.len == 3U) {
            push_fmt("OK:%04X:MODE=%s:GAIN=%u:BUZZER=%s:FILTER=%u",
                     node.did,
                     (rsp.data[0] == GW_NODE_MODE_ACTIVE) ? "ACTIVE" : "ANSWER",
                     rsp.data[1], rsp.data[2] ? "ON" : "OFF",
                     (unsigned)get_node_filter_sec(node.did));
        } else {
            push_fmt("ERR:%s", (rsp.cmd == I2C_RSP_NACK) ? i2c_err_str(rsp.status) : "EXEC_FAIL");
        }
        break;

    case GW_CMD_SET_MODE:
    case GW_CMD_SET_GAIN:
    case GW_CMD_SET_BUZZER: {
        uint8_t payload[3] = { GW_CFG_UNCHANGED, GW_CFG_UNCHANGED, GW_CFG_UNCHANGED };
        if (cmd->type == GW_CMD_SET_MODE) {
            payload[0] = (cmd->work_mode == CMD_MODE_ACTIVE) ? GW_NODE_MODE_ACTIVE : GW_NODE_MODE_ANSWER;
        } else if (cmd->type == GW_CMD_SET_GAIN) {
            payload[1] = cmd->rx_gain;
        } else {
            payload[2] = cmd->buzzer_enabled ? 1U : 0U;
        }
        err = i2c_master_mgr_transact(node.i2c_addr, I2C_CMD_RFID_SET_CFG, payload, 3U,
                                      GW_TIMEOUT_CFG_MS, &rsp, &retries);
        if (err != ESP_OK) {
            dev_registry_set_online(node.did, false);
            push_fmt("ERR:NODE_OFFLINE");
            return;
        }
        dev_registry_set_online(node.did, true);
        if (rsp.cmd == I2C_RSP_ACK && rsp.len == 3U) {
            (void)dev_registry_update_cfg(node.did, rsp.data[0], rsp.data[1], rsp.data[2] != 0U);
            if (cmd->type == GW_CMD_SET_MODE) {
                push_fmt("OK:%04X:MODE=%s", node.did,
                         (rsp.data[0] == GW_NODE_MODE_ACTIVE) ? "ACTIVE" : "ANSWER");
            } else if (cmd->type == GW_CMD_SET_GAIN) {
                push_fmt("OK:%04X:GAIN=%u", node.did, rsp.data[1]);
            } else {
                push_fmt("OK:%04X:BUZZER=%s", node.did, rsp.data[2] ? "ON" : "OFF");
            }
        } else {
            push_fmt("ERR:%s", (rsp.cmd == I2C_RSP_NACK) ? i2c_err_str(rsp.status) : "EXEC_FAIL");
        }
        break;
    }

    case GW_CMD_INV_START:
        err = i2c_master_mgr_transact(node.i2c_addr, I2C_CMD_RFID_INV_START, NULL, 0U,
                                      GW_TIMEOUT_CFG_MS, &rsp, &retries);
        if (err != ESP_OK) {
            dev_registry_set_online(node.did, false);
            push_fmt("ERR:NODE_OFFLINE");
            return;
        }
        dev_registry_set_online(node.did, true);
        if (rsp.cmd == I2C_RSP_ACK) {
            (void)dev_registry_update_cfg(node.did, GW_NODE_MODE_ACTIVE, node.rx_gain, node.buzzer_enabled);
            push_fmt("OK:%04X:INV=STARTED", node.did);
        } else {
            push_fmt("ERR:%s", i2c_err_str(rsp.status));
        }
        break;

    case GW_CMD_INV_STOP:
        err = i2c_master_mgr_transact(node.i2c_addr, I2C_CMD_RFID_INV_STOP, NULL, 0U,
                                      GW_TIMEOUT_CFG_MS, &rsp, &retries);
        if (err != ESP_OK) {
            dev_registry_set_online(node.did, false);
            push_fmt("ERR:NODE_OFFLINE");
            return;
        }
        dev_registry_set_online(node.did, true);
        if (rsp.cmd == I2C_RSP_ACK) {
            push_fmt("OK:%04X:INV=STOPPED", node.did);
        } else {
            push_fmt("ERR:%s", i2c_err_str(rsp.status));
        }
        break;

    case GW_CMD_READ_UID:
        err = i2c_master_mgr_transact(node.i2c_addr, I2C_CMD_RFID_READ_UID, NULL, 0U,
                                      GW_TIMEOUT_RFID_MS, &rsp, &retries);
        if (err != ESP_OK) {
            dev_registry_set_online(node.did, false);
            push_fmt("ERR:NODE_OFFLINE");
            return;
        }
        dev_registry_set_online(node.did, true);
        if (rsp.cmd == I2C_RSP_ACK && rsp.len >= 2U && (size_t)rsp.data[0] + 1U <= rsp.len) {
            char uid_hex[24];
            format_hex(&rsp.data[1], rsp.data[0], uid_hex, sizeof(uid_hex));
            push_fmt("OK:%04X:UID=%s", node.did, uid_hex);
        } else if (rsp.cmd == I2C_RSP_NACK) {
            push_fmt("ERR:%s", i2c_err_str(rsp.status));
        } else {
            push_fmt("ERR:EXEC_FAIL");
        }
        break;

    case GW_CMD_READ_BLK:
        err = i2c_master_mgr_transact(node.i2c_addr, I2C_CMD_RFID_READ_BLK,
                                      &cmd->block_addr, 1U, GW_TIMEOUT_RFID_MS, &rsp, &retries);
        if (err != ESP_OK) {
            dev_registry_set_online(node.did, false);
            push_fmt("ERR:NODE_OFFLINE");
            return;
        }
        dev_registry_set_online(node.did, true);
        if (rsp.cmd == I2C_RSP_ACK && rsp.len == 16U) {
            char hex[34];
            format_hex(rsp.data, 16U, hex, sizeof(hex));
            push_fmt("OK:%04X:READ_B%u=%s", node.did, cmd->block_addr, hex);
        } else if (rsp.cmd == I2C_RSP_NACK) {
            push_fmt("ERR:%s", i2c_err_str(rsp.status));
        } else {
            push_fmt("ERR:EXEC_FAIL");
        }
        break;

    case GW_CMD_WRITE_BLK: {
        uint8_t payload[17];
        payload[0] = cmd->block_addr;
        memcpy(&payload[1], cmd->write_data, 16U);
        err = i2c_master_mgr_transact(node.i2c_addr, I2C_CMD_RFID_WRITE_BLK,
                                      payload, sizeof(payload), GW_TIMEOUT_RFID_MS, &rsp, &retries);
        if (err != ESP_OK) {
            dev_registry_set_online(node.did, false);
            push_fmt("ERR:NODE_OFFLINE");
            return;
        }
        dev_registry_set_online(node.did, true);
        if (rsp.cmd == I2C_RSP_ACK) {
            push_fmt("OK:%04X:WRITE_OK", node.did);
        } else {
            push_fmt("ERR:%s", i2c_err_str(rsp.status));
        }
        break;
    }

    case GW_CMD_SET_FILTER:
        set_node_filter_sec(node.did, cmd->filter_sec);
        push_fmt("OK:%04X:FILTER=%u", node.did, (unsigned)cmd->filter_sec);
        break;

    default:
        push_fmt("ERR:INVALID_CMD");
        break;
    }
}

static void handle_cmd(const gw_parsed_cmd_t *cmd)
{
    switch (cmd->type) {
    case GW_CMD_SCAN_BUS: {
        uint8_t addrs[GW_MAX_NODES];
        size_t found = i2c_master_mgr_scan_bus(addrs, GW_MAX_NODES);
        for (size_t i = 0U; i < found; i++) {
            i2c_identity_t id;
            if (i2c_master_mgr_read_identity(addrs[i], &id) == ESP_OK) {
                push_fmt("SCAN:ADDR=%02X:VID=%04X:DID=%04X", addrs[i], id.vid, id.did);
            } else {
                push_fmt("SCAN:ADDR=%02X", addrs[i]);
            }
        }
        push_fmt("OK:SCAN_BUS:COUNT=%u", (unsigned)found);
        break;
    }

    case GW_CMD_LIST_DEV: {
        dev_node_t nodes[GW_MAX_NODES];
        size_t count = dev_registry_list(nodes, GW_MAX_NODES);
        for (size_t i = 0U; i < count; i++) {
            push_fmt("NODE:%04X:VID=%04X:ADDR=%02X:%s",
                     nodes[i].did, nodes[i].vid, nodes[i].i2c_addr,
                     nodes[i].online ? "ONLINE" : "OFFLINE");
        }
        if (count == 0U) {
            push_fmt("OK:LIST_DEV:COUNT=0");
        }
        break;
    }

    case GW_CMD_INIT_DEV: {
        dev_reg_err_t rerr = DEV_REG_OK;
        uint8_t mode = (cmd->work_mode == CMD_MODE_ACTIVE) ? GW_NODE_MODE_ACTIVE : GW_NODE_MODE_ANSWER;
        if (dev_registry_init_dev(cmd->i2c_addr, cmd->vid, cmd->did,
                                  mode, cmd->rx_gain, cmd->buzzer_enabled, &rerr) == ESP_OK) {
            push_fmt("OK:INIT_DEV:%04X:ADDR=%02X:READY", cmd->did, cmd->i2c_addr);
        } else {
            push_fmt("ERR:%s", dev_reg_err_str(rerr));
        }
        break;
    }

    case GW_CMD_REMOVE_DEV: {
        dev_reg_err_t rerr = DEV_REG_OK;
        if (dev_registry_remove_dev(cmd->did, &rerr) == ESP_OK) {
            push_fmt("OK:REMOVE_DEV:%04X", cmd->did);
        } else {
            push_fmt("ERR:%s", dev_reg_err_str(rerr));
        }
        break;
    }

    case GW_CMD_BUS_RECOVERY:
        if (i2c_master_mgr_bus_recovery() == ESP_OK) {
            push_fmt("OK:BUS_RECOVERY");
        } else {
            push_fmt("ERR:BUS_RECOVERY_FAIL");
        }
        break;

    case GW_CMD_STATUS: {
        UBaseType_t i2c_hwm = (s_i2c_task_handle != NULL) ? uxTaskGetStackHighWaterMark(s_i2c_task_handle) : 0;
        UBaseType_t irq_hwm = (s_irq_task_handle != NULL) ? uxTaskGetStackHighWaterMark(s_irq_task_handle) : 0;
        TaskHandle_t cli_h = uart_cli_get_task_handle();
        UBaseType_t cli_hwm = (cli_h != NULL) ? uxTaskGetStackHighWaterMark(cli_h) : 0;
        TaskHandle_t ble_h = ble_gatt_mgr_get_notify_task_handle();
        UBaseType_t ble_hwm = (ble_h != NULL) ? uxTaskGetStackHighWaterMark(ble_h) : 0;
        push_fmt("OK:STATUS:HEAP=%" PRIu32 "B:I2C_HWM=%lu:IRQ_HWM=%lu:CLI_HWM=%lu:BLE_HWM=%lu:BLE=%s",
                 esp_get_free_heap_size(),
                 (unsigned long)i2c_hwm,
                 (unsigned long)irq_hwm,
                 (unsigned long)cli_hwm,
                 (unsigned long)ble_hwm,
                 ble_gatt_mgr_is_connected() ? "CONN" : "ADV");
        break;
    }

    default:
        handle_node_cmd(cmd);
        break;
    }
}

static void i2c_master_task(void *arg)
{
    (void)arg;
    probe_all_registered_nodes();

    gw_parsed_cmd_t cmd;
    while (1) {
        if (xQueueReceive(s_cmd_queue, &cmd, portMAX_DELAY) == pdTRUE) {
            handle_cmd(&cmd);
        }
    }
}

static void IRAM_ATTR gpio_irq_isr(void *arg)
{
    (void)arg;
    BaseType_t hpw = pdFALSE;
    if (s_irq_task_handle != NULL) {
        vTaskNotifyGiveFromISR(s_irq_task_handle, &hpw);
        portYIELD_FROM_ISR(hpw);
    }
}

static void drain_node_events(void)
{
    dev_node_t nodes[GW_MAX_NODES];
    size_t count = dev_registry_list(nodes, GW_MAX_NODES);

    for (size_t i = 0U; i < count; i++) {
        if (!nodes[i].online) {
            continue;
        }
        uint8_t st[I2C_STATUS_SIZE] = {0};
        if (i2c_master_mgr_read_status(nodes[i].i2c_addr, st) != ESP_OK) {
            continue;
        }
        if (st[1] == 0U) {
            continue;
        }

        i2c_rsp_frame_t evt;
        if (i2c_master_mgr_read_event(nodes[i].i2c_addr, &evt) != ESP_OK) {
            continue;
        }
        if (evt.cmd != I2C_EVT_TAG_REPORT || evt.len < 2U) {
            continue;
        }
        uint8_t uid_len = evt.data[0];
        if (uid_len == 0U || uid_len > 10U || ((size_t)uid_len + 1U) > evt.len) {
            continue;
        }

        int64_t now_us = esp_timer_get_time();
        if (is_duplicate_uid(nodes[i].did, &evt.data[1], uid_len, now_us)) {
            continue;
        }

        char uid_hex[24];
        format_hex(&evt.data[1], uid_len, uid_hex, sizeof(uid_hex));
        ESP_LOGI(TAG, "IRQ Event -> TAG:%04X:UID=%s", nodes[i].did, uid_hex);
        push_fmt("TAG:%04X:UID=%s", nodes[i].did, uid_hex);
    }
}

static void irq_event_task(void *arg)
{
    (void)arg;
    esp_err_t isr_err = gpio_install_isr_service(0);
    if (isr_err != ESP_OK && isr_err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "gpio_install_isr_service: %s", esp_err_to_name(isr_err));
    }

    (void)gpio_set_intr_type(CONFIG_GW_PIN_IRQ, GPIO_INTR_NEGEDGE);
    (void)gpio_isr_handler_add(CONFIG_GW_PIN_IRQ, gpio_irq_isr, NULL);

    while (1) {
        uint32_t notified = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(GW_IRQ_POLL_FALLBACK_MS));
        if (notified == 0U && gpio_get_level(CONFIG_GW_PIN_IRQ) != 0) {
            continue;
        }
        for (uint32_t pass = 0U; pass < GW_IRQ_MAX_PASSES; pass++) {
            drain_node_events();
            if (gpio_get_level(CONFIG_GW_PIN_IRQ) != 0) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
}

esp_err_t gw_orchestrator_start(void)
{
    memset(s_debounce, 0, sizeof(s_debounce));

    s_cmd_queue = xQueueCreate(GW_CMD_QUEUE_DEPTH, sizeof(gw_parsed_cmd_t));
    s_rsp_queue = xQueueCreate(GW_RSP_QUEUE_DEPTH, GW_RSP_MSG_MAX);
    if (s_cmd_queue == NULL || s_rsp_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    BaseType_t ok1 = xTaskCreate(i2c_master_task, "i2c_master",
                                 GW_TASK_STACK_I2C_MASTER, NULL,
                                 GW_TASK_PRIO_I2C_MASTER, &s_i2c_task_handle);
    BaseType_t ok2 = xTaskCreate(irq_event_task, "irq_event",
                                 GW_TASK_STACK_IRQ_EVENT, NULL,
                                 GW_TASK_PRIO_IRQ_EVENT, &s_irq_task_handle);
    if (ok1 != pdPASS || ok2 != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Orchestrator started (i2c_master Prio %d, irq_event Prio %d)",
             GW_TASK_PRIO_I2C_MASTER, GW_TASK_PRIO_IRQ_EVENT);
    return ESP_OK;
}

bool gw_orchestrator_submit_cmd(const gw_parsed_cmd_t *cmd, TickType_t wait_ticks)
{
    if (s_cmd_queue == NULL || cmd == NULL) {
        return false;
    }
    return (xQueueSend(s_cmd_queue, cmd, wait_ticks) == pdTRUE);
}

bool gw_orchestrator_push_rsp(const char *msg, TickType_t wait_ticks)
{
    if (s_rsp_queue == NULL || msg == NULL) {
        return false;
    }
    char slot[GW_RSP_MSG_MAX];
    snprintf(slot, sizeof(slot), "%s", msg);
    return (xQueueSend(s_rsp_queue, slot, wait_ticks) == pdTRUE);
}

bool gw_orchestrator_pop_rsp(char *out_buf, size_t out_cap, TickType_t wait_ticks)
{
    if (s_rsp_queue == NULL || out_buf == NULL || out_cap == 0U) {
        return false;
    }
    char slot[GW_RSP_MSG_MAX];
    if (xQueueReceive(s_rsp_queue, slot, wait_ticks) != pdTRUE) {
        return false;
    }
    snprintf(out_buf, out_cap, "%s", slot);
    return true;
}
