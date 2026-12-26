#ifndef I2C_SLAVE_MGR_H
#define I2C_SLAVE_MGR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c_proto.h"

esp_err_t i2c_slave_mgr_start(void);
void i2c_slave_mgr_submit_rsp(const i2c_rsp_frame_t *rsp);
void i2c_slave_mgr_post_tag_event(const uint8_t *uid, uint8_t uid_len);
bool i2c_slave_mgr_test_loopback(void);
uint32_t i2c_slave_mgr_get_rx_overflow(void);
TaskHandle_t i2c_slave_mgr_get_task_handle(void);

#endif /* I2C_SLAVE_MGR_H */
