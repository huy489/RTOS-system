#include <inttypes.h>
#include "ble_gatt_mgr.h"
#include "cmd_parser.h"
#include "dev_registry.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gw_orchestrator.h"
#include "i2c_master_mgr.h"
#include "sdkconfig.h"
#include "uart_cli.h"

static const char *TAG = "MCU1_GW";

static void on_ble_rx_line(const char *line)
{
    gw_parsed_cmd_t cmd;
    if (!cmd_parser_parse(line, &cmd)) {
        (void)gw_orchestrator_push_rsp("ERR:INVALID_CMD", pdMS_TO_TICKS(20));
        return;
    }
    if (!gw_orchestrator_submit_cmd(&cmd, pdMS_TO_TICKS(100))) {
        (void)gw_orchestrator_push_rsp("ERR:BUSY", pdMS_TO_TICKS(20));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "==================================================");
    ESP_LOGI(TAG, "Booting %s (ESP-IDF %s)", CONFIG_GW_NAME, IDF_VER);
    ESP_LOGI(TAG, "FreeRTOS : tick rate = %lu Hz (1 tick = %lu ms)",
             (unsigned long)configTICK_RATE_HZ, (unsigned long)portTICK_PERIOD_MS);
    ESP_LOGI(TAG, "I2C Bus  : SDA=%d, SCL=%d, IRQ=%d @ %d Hz",
             CONFIG_GW_PIN_I2C_SDA, CONFIG_GW_PIN_I2C_SCL,
             CONFIG_GW_PIN_IRQ, CONFIG_GW_I2C_FREQ_HZ);
    ESP_LOGI(TAG, "==================================================");

    ESP_ERROR_CHECK(i2c_master_mgr_init());
    ESP_ERROR_CHECK(dev_registry_init());
    vTaskDelay(pdMS_TO_TICKS(100));

    ESP_ERROR_CHECK(gw_orchestrator_start());
    ESP_ERROR_CHECK(uart_cli_start());
    ble_gatt_mgr_set_rx_cb(on_ble_rx_line);
    ESP_ERROR_CHECK(ble_gatt_mgr_init());
    ESP_ERROR_CHECK(ble_gatt_mgr_start_notify_task());

    ESP_LOGI(TAG, "Gateway ready (free_heap=%" PRIu32 " B).", esp_get_free_heap_size());
}
