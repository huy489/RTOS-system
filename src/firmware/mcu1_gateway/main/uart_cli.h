#ifndef UART_CLI_H
#define UART_CLI_H

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize UART0 CLI reader/printer task (Prio 3) using shared cmd_parser.
 */
esp_err_t uart_cli_start(void);

/**
 * @brief Return uart_cli task handle for stack high-water-mark diagnostics.
 */
TaskHandle_t uart_cli_get_task_handle(void);

#ifdef __cplusplus
}
#endif

#endif /* UART_CLI_H */
