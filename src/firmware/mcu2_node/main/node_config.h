#ifndef NODE_CONFIG_H
#define NODE_CONFIG_H

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "i2c_proto.h"

#define NODE_MODE_ANSWER        0U
#define NODE_MODE_ACTIVE        1U
#define NODE_CFG_UNCHANGED      0xFFU

/* FreeRTOS Priorities per CONSENSUS-001 & PRD-001: i2c_slave(6) > rfid_worker(5) > local_cli(3) */
#define TASK_PRIO_I2C_SLAVE     6
#define TASK_PRIO_RFID_WORKER   5
#define TASK_PRIO_LOCAL_CLI     3

#define TASK_STACK_I2C_SLAVE    4096
#define TASK_STACK_RFID_WORKER  4096
#define TASK_STACK_LOCAL_CLI    4096

typedef struct {
    uint8_t work_mode;      /* NODE_MODE_ANSWER / NODE_MODE_ACTIVE */
    uint8_t rx_gain;        /* 0..7 (18..48 dB) */
    bool buzzer_enabled;
    bool inv_running;
} node_rfid_cfg_t;

typedef struct {
    uint8_t seq;
    uint8_t cmd;
    uint8_t len;
    uint8_t payload[I2C_MAX_PAYLOAD];
    QueueHandle_t reply_queue; /* NULL => route response to I2C Response Mailbox (0x20) */
} rfid_job_t;

#endif /* NODE_CONFIG_H */
