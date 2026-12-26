#ifndef BLE_GATT_MGR_H
#define BLE_GATT_MGR_H

#include <stdbool.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Callback invoked when a trimmed ASCII command line is written to 0xABF1.
 */
typedef void (*ble_gatt_rx_cb_t)(const char *line);

/**
 * @brief Initialize NimBLE BLE stack, GATT Service 0xABF0 (0xABF1/0xABF2),
 *        ble_conn_mutex, GAP advertising (ESP32_RFID_GW), and host task.
 */
esp_err_t ble_gatt_mgr_init(void);

/**
 * @brief Start ble_notify_task (Prio 4) as the single consumer of rsp_queue:
 *        prints every response/event to Console (AC-14) and notifies 0xABF2.
 */
esp_err_t ble_gatt_mgr_start_notify_task(void);

/**
 * @brief Get task handle of ble_notify_task for Stack High-Water Mark checks.
 */
TaskHandle_t ble_gatt_mgr_get_notify_task_handle(void);

/**
 * @brief Register upper-layer handler for ASCII commands received on 0xABF1.
 *        When NULL, incoming writes echo back "ECHO:<line>" via 0xABF2 notify.
 */
void ble_gatt_mgr_set_rx_cb(ble_gatt_rx_cb_t cb);

/**
 * @brief Check whether a BLE central client is currently connected (thread-safe).
 */
bool ble_gatt_mgr_is_connected(void);

/**
 * @brief Update cached response value for 0xABF2 Read and send BLE Notification
 *        if a client is connected and subscribed via CCCD.
 */
esp_err_t ble_gatt_mgr_notify(const char *msg);

#ifdef __cplusplus
}
#endif

#endif /* BLE_GATT_MGR_H */
