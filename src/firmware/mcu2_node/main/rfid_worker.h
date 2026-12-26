#ifndef RFID_WORKER_H
#define RFID_WORKER_H

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "node_config.h"
#include "rc522_spi.h"

esp_err_t rfid_worker_start(rc522_handle_t rc522);
bool rfid_worker_submit_job(const rfid_job_t *job, TickType_t wait_ticks);
void rfid_worker_get_cfg(node_rfid_cfg_t *out_cfg);
TaskHandle_t rfid_worker_get_task_handle(void);

#endif /* RFID_WORKER_H */
