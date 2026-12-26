#include <stdio.h>
#include <string.h>
#include "cmd_parser.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gw_config.h"
#include "gw_orchestrator.h"
#include "uart_cli.h"

static const char *TAG = "UART_CLI";

#define CLI_UART_PORT   UART_NUM_0
#define CLI_RX_BUF_SIZE 256
#define CLI_LINE_MAX    159U

static TaskHandle_t s_cli_task_handle = NULL;

static void uart_cli_task(void *arg)
{
    (void)arg;
    char line[CLI_LINE_MAX + 1U];
    size_t pos = 0U;

    ESP_LOGI(TAG, "UART0 CLI ready (115200 8N1). Commands: SCAN_BUS, LIST_DEV, INIT_DEV, REMOVE_DEV, STATUS, BUS_RECOVERY, <DID>:...");

    while (1) {
        uint8_t ch = 0U;
        int n = uart_read_bytes(CLI_UART_PORT, &ch, 1U, pdMS_TO_TICKS(50));
        if (n <= 0) {
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            if (pos == 0U) {
                continue;
            }
            line[pos] = '\0';
            pos = 0U;

            gw_parsed_cmd_t cmd;
            if (!cmd_parser_parse(line, &cmd)) {
                (void)gw_orchestrator_push_rsp("ERR:INVALID_CMD", pdMS_TO_TICKS(20));
            } else if (!gw_orchestrator_submit_cmd(&cmd, pdMS_TO_TICKS(100))) {
                (void)gw_orchestrator_push_rsp("ERR:BUSY", pdMS_TO_TICKS(20));
            }
            continue;
        }
        if (ch == 0x08U || ch == 0x7FU) {
            if (pos > 0U) {
                pos--;
            }
            continue;
        }
        if (pos < CLI_LINE_MAX) {
            line[pos++] = (char)ch;
        }
    }
}

esp_err_t uart_cli_start(void)
{
    if (!uart_is_driver_installed(CLI_UART_PORT)) {
        esp_err_t err = uart_driver_install(CLI_UART_PORT, CLI_RX_BUF_SIZE, 0, 0, NULL, 0);
        if (err != ESP_OK) {
            return err;
        }
    }
    BaseType_t ok = xTaskCreate(uart_cli_task, "uart_cli",
                                GW_TASK_STACK_UART_CLI, NULL,
                                GW_TASK_PRIO_UART_CLI, &s_cli_task_handle);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

TaskHandle_t uart_cli_get_task_handle(void)
{
    return s_cli_task_handle;
}
