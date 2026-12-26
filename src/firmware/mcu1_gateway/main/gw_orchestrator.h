#ifndef GW_ORCHESTRATOR_H
#define GW_ORCHESTRATOR_H

#include <stdbool.h>
#include <stddef.h>
#include "cmd_parser.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GW_RSP_MSG_MAX 128U

/**
 * @brief Create queues and start i2c_master_task (Prio 6) and irq_event_task (Prio 7).
 */
esp_err_t gw_orchestrator_start(void);

/**
 * @brief Submit a parsed command to i2c_master_task.
 */
bool gw_orchestrator_submit_cmd(const gw_parsed_cmd_t *cmd, TickType_t wait_ticks);

/**
 * @brief Push an ASCII response/event string onto rsp_queue (consumed by UART CLI / BLE Notify).
 */
bool gw_orchestrator_push_rsp(const char *msg, TickType_t wait_ticks);

/**
 * @brief Pop the next ASCII response/event string from rsp_queue.
 */
bool gw_orchestrator_pop_rsp(char *out_buf, size_t out_cap, TickType_t wait_ticks);

#ifdef __cplusplus
}
#endif

#endif /* GW_ORCHESTRATOR_H */
