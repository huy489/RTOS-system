#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "circular_buffer.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "i2c_slave_mgr.h"
#include "local_cli.h"
#include "node_config.h"
#include "rfid_worker.h"
#include "sdkconfig.h"

static QueueHandle_t s_reply_q = NULL;
static TaskHandle_t s_cli_task = NULL;
static uint8_t s_cli_seq = 0;

static void send_and_print_job(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
    rfid_job_t job = {
        .seq = ++s_cli_seq,
        .cmd = cmd,
        .len = len,
        .reply_queue = s_reply_q,
    };
    if (len > 0U && payload != NULL) {
        memcpy(job.payload, payload, len);
    }

    xQueueReset(s_reply_q);
    if (!rfid_worker_submit_job(&job, pdMS_TO_TICKS(100))) {
        printf("ERR:QUEUE_FULL\n");
        return;
    }

    i2c_rsp_frame_t rsp;
    if (xQueueReceive(s_reply_q, &rsp, pdMS_TO_TICKS(1500)) != pdTRUE) {
        printf("ERR:TIMEOUT\n");
        return;
    }

    if (rsp.cmd == I2C_RSP_NACK) {
        printf("ERR:%s\n", i2c_err_str(rsp.status));
        return;
    }

    if (cmd == I2C_CMD_RFID_GET_CFG || cmd == I2C_CMD_RFID_SET_CFG) {
        printf("OK:MODE=%s GAIN=%u BUZZER=%s\n",
               (rsp.data[0] == NODE_MODE_ACTIVE) ? "ACTIVE" : "ANSWER",
               rsp.data[1], rsp.data[2] ? "ON" : "OFF");
    } else if (cmd == I2C_CMD_RFID_READ_UID && rsp.len >= 5U) {
        printf("OK:UID=%02X%02X%02X%02X\n",
               rsp.data[1], rsp.data[2], rsp.data[3], rsp.data[4]);
    } else if (cmd == I2C_CMD_RFID_READ_BLK && rsp.len == 16U) {
        printf("OK:READ=");
        for (int i = 0; i < 16; i++) {
            printf("%02X", rsp.data[i]);
        }
        printf(" (");
        for (int i = 0; i < 16; i++) {
            char c = (rsp.data[i] >= 32U && rsp.data[i] <= 126U) ? (char)rsp.data[i] : '.';
            putchar(c);
        }
        printf(")\n");
    } else if (cmd == I2C_CMD_RFID_WRITE_BLK) {
        printf("OK:WRITE_OK\n");
    } else {
        printf("OK\n");
    }
}

static void cmd_status(void)
{
    node_rfid_cfg_t cfg = {0};
    rfid_worker_get_cfg(&cfg);
    printf("NODE=%s ADDR=0x%02X VID=0x%04X DID=0x%04X\n",
           CONFIG_NODE_NAME, CONFIG_NODE_I2C_ADDR, CONFIG_NODE_VID, CONFIG_NODE_DID);
    printf("CFG:MODE=%s GAIN=%u BUZZER=%s INV=%s\n",
           (cfg.work_mode == NODE_MODE_ACTIVE) ? "ACTIVE" : "ANSWER",
           cfg.rx_gain, cfg.buzzer_enabled ? "ON" : "OFF", cfg.inv_running ? "ON" : "OFF");
    printf("CBUF_RX_OVERFLOW=%lu\n", (unsigned long)i2c_slave_mgr_get_rx_overflow());
    printf("STACK_HWM: i2c_slave=%u rfid_worker=%u local_cli=%u\n",
           (unsigned)uxTaskGetStackHighWaterMark(i2c_slave_mgr_get_task_handle()),
           (unsigned)uxTaskGetStackHighWaterMark(rfid_worker_get_task_handle()),
           (unsigned)uxTaskGetStackHighWaterMark(s_cli_task));
}

static void cmd_test_cbuf(void)
{
    cbuf_t cb;
    cbuf_init(&cb);
    for (uint16_t i = 0; i < CBUF_MAX_USABLE; i++) {
        (void)cbuf_push(&cb, (uint8_t)i);
    }
    for (int i = 0; i < 10; i++) {
        (void)cbuf_push_isr(&cb, 0xEEU);
    }
    uint8_t first = 0xFFU;
    bool ok = cbuf_pop(&cb, &first) && (first == 0U) && (cbuf_get_overflow_count(&cb) == 10U);
    printf("[%s] TEST_CBUF AC-02 overflow_count=%lu first_byte=0x%02X\n",
           ok ? "PASS" : "FAIL", (unsigned long)cbuf_get_overflow_count(&cb), first);
}

static void execute_line(char *line)
{
    while (*line && isspace((unsigned char)*line)) {
        line++;
    }
    size_t len = strlen(line);
    while (len > 0 && isspace((unsigned char)line[len - 1])) {
        line[--len] = '\0';
    }
    if (len == 0) {
        return;
    }

    char upper[128];
    size_t n = (len < sizeof(upper) - 1) ? len : (sizeof(upper) - 1);
    for (size_t i = 0; i < n; i++) {
        upper[i] = (char)toupper((unsigned char)line[i]);
    }
    upper[n] = '\0';

    if (strcmp(upper, "HELP") == 0) {
        printf("Commands: HELP | STATUS | GET_CFG | MODE <ANSWER|ACTIVE> | INV <START|STOP>\n");
        printf("          GAIN <0..7> | BUZZER <ON|OFF> | READ_UID | READ <BLK> | WRITE <BLK> <TEXT>\n");
        printf("          TEST_CBUF | TEST_I2C_LOOP\n");
    } else if (strcmp(upper, "STATUS") == 0) {
        cmd_status();
    } else if (strcmp(upper, "GET_CFG") == 0) {
        send_and_print_job(I2C_CMD_RFID_GET_CFG, NULL, 0U);
    } else if (strncmp(upper, "MODE ", 5) == 0) {
        uint8_t p[3] = { NODE_CFG_UNCHANGED, NODE_CFG_UNCHANGED, NODE_CFG_UNCHANGED };
        if (strcmp(upper + 5, "ACTIVE") == 0) {
            p[0] = NODE_MODE_ACTIVE;
        } else if (strcmp(upper + 5, "ANSWER") == 0) {
            p[0] = NODE_MODE_ANSWER;
        } else {
            printf("ERR:INVALID_CMD\n");
            return;
        }
        send_and_print_job(I2C_CMD_RFID_SET_CFG, p, 3U);
    } else if (strcmp(upper, "INV START") == 0) {
        send_and_print_job(I2C_CMD_RFID_INV_START, NULL, 0U);
    } else if (strcmp(upper, "INV STOP") == 0) {
        send_and_print_job(I2C_CMD_RFID_INV_STOP, NULL, 0U);
    } else if (strncmp(upper, "GAIN ", 5) == 0) {
        int g = atoi(upper + 5);
        if (g < 0 || g > 7) {
            printf("ERR:INVALID_CMD\n");
            return;
        }
        uint8_t p[3] = { NODE_CFG_UNCHANGED, (uint8_t)g, NODE_CFG_UNCHANGED };
        send_and_print_job(I2C_CMD_RFID_SET_CFG, p, 3U);
    } else if (strncmp(upper, "BUZZER ", 7) == 0) {
        uint8_t p[3] = { NODE_CFG_UNCHANGED, NODE_CFG_UNCHANGED, NODE_CFG_UNCHANGED };
        if (strcmp(upper + 7, "ON") == 0) {
            p[2] = 1U;
        } else if (strcmp(upper + 7, "OFF") == 0) {
            p[2] = 0U;
        } else {
            printf("ERR:INVALID_CMD\n");
            return;
        }
        send_and_print_job(I2C_CMD_RFID_SET_CFG, p, 3U);
    } else if (strcmp(upper, "READ_UID") == 0) {
        send_and_print_job(I2C_CMD_RFID_READ_UID, NULL, 0U);
    } else if (strncmp(upper, "READ ", 5) == 0) {
        uint8_t blk = (uint8_t)atoi(upper + 5);
        send_and_print_job(I2C_CMD_RFID_READ_BLK, &blk, 1U);
    } else if (strncmp(upper, "WRITE ", 6) == 0) {
        char *sp = strchr(line + 6, ' ');
        if (sp == NULL) {
            printf("ERR:INVALID_CMD\n");
            return;
        }
        uint8_t p[17] = {0};
        p[0] = (uint8_t)atoi(line + 6);
        size_t tlen = strlen(sp + 1);
        if (tlen > 16U) {
            tlen = 16U;
        }
        memcpy(&p[1], sp + 1, tlen);
        send_and_print_job(I2C_CMD_RFID_WRITE_BLK, p, 17U);
    } else if (strcmp(upper, "TEST_CBUF") == 0) {
        cmd_test_cbuf();
    } else if (strcmp(upper, "TEST_I2C_LOOP") == 0) {
        bool ok = i2c_slave_mgr_test_loopback();
        printf("[%s] TEST_I2C_LOOP (cbuf -> i2c_slave_task -> rfid_worker -> Mailbox 0x20 CRC16)\n",
               ok ? "PASS" : "FAIL");
    } else {
        printf("ERR:INVALID_CMD (type HELP)\n");
    }
}

static void local_cli_task(void *arg)
{
    (void)arg;
    char line[128];
    size_t pos = 0;
    uint8_t ch = 0;

    while (1) {
        int n = uart_read_bytes(UART_NUM_0, &ch, 1, pdMS_TO_TICKS(100));
        if (n <= 0) {
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            if (pos > 0) {
                line[pos] = '\0';
                execute_line(line);
                pos = 0;
            }
        } else if (pos < sizeof(line) - 1) {
            line[pos++] = (char)ch;
        }
    }
}

esp_err_t local_cli_start(void)
{
    s_reply_q = xQueueCreate(1, sizeof(i2c_rsp_frame_t));
    if (s_reply_q == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (!uart_is_driver_installed(UART_NUM_0)) {
        esp_err_t err = uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0);
        if (err != ESP_OK) {
            return err;
        }
    }
    BaseType_t ok = xTaskCreate(local_cli_task, "local_cli",
                                TASK_STACK_LOCAL_CLI, NULL,
                                TASK_PRIO_LOCAL_CLI, &s_cli_task);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}
