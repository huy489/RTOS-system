#include <inttypes.h>
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "i2c_slave_mgr.h"
#include "local_cli.h"
#include "rc522_spi.h"
#include "rfid_worker.h"
#include "sdkconfig.h"

static const char *TAG = "MCU2_NODE";

void app_main(void)
{
    ESP_LOGI(TAG, "==================================================");
    ESP_LOGI(TAG, "Booting %s (ESP-IDF %s)", CONFIG_NODE_NAME, IDF_VER);
    ESP_LOGI(TAG, "Identity : I2C_ADDR=0x%02X | VID=0x%04X | DID=0x%04X",
             CONFIG_NODE_I2C_ADDR, CONFIG_NODE_VID, CONFIG_NODE_DID);
    ESP_LOGI(TAG, "FreeRTOS : tick rate = %lu Hz (1 tick = %lu ms)",
             (unsigned long)configTICK_RATE_HZ, (unsigned long)portTICK_PERIOD_MS);
    ESP_LOGI(TAG, "RC522 SPI: SCK=%d, MISO=%d, MOSI=%d, CS=%d, RST=%d",
             CONFIG_NODE_PIN_SPI_SCK, CONFIG_NODE_PIN_SPI_MISO,
             CONFIG_NODE_PIN_SPI_MOSI, CONFIG_NODE_PIN_SPI_CS,
             CONFIG_NODE_PIN_RC522_RST);
    ESP_LOGI(TAG, "I2C/Aux  : SDA=%d, SCL=%d, IRQ=%d, BUZZER=%d",
             CONFIG_NODE_PIN_I2C_SDA, CONFIG_NODE_PIN_I2C_SCL,
             CONFIG_NODE_PIN_IRQ, CONFIG_NODE_PIN_BUZZER);
    ESP_LOGI(TAG, "==================================================");

    rc522_config_t rc_cfg = {
        .spi_host = SPI3_HOST,
        .pin_sck = CONFIG_NODE_PIN_SPI_SCK,
        .pin_miso = CONFIG_NODE_PIN_SPI_MISO,
        .pin_mosi = CONFIG_NODE_PIN_SPI_MOSI,
        .pin_cs = CONFIG_NODE_PIN_SPI_CS,
        .pin_rst = CONFIG_NODE_PIN_RC522_RST,
        .clock_hz = 4000000,
        .default_rx_gain = 4,
    };

    rc522_handle_t rc522 = NULL;
    if (rc522_init(&rc_cfg, &rc522) != ESP_OK) {
        ESP_LOGE(TAG, "RC522 init failed (continuing with CLI & I2C Slave)");
    }

    ESP_ERROR_CHECK(rfid_worker_start(rc522));
    ESP_ERROR_CHECK(i2c_slave_mgr_start());
    ESP_ERROR_CHECK(local_cli_start());

    ESP_LOGI(TAG, "Node ready (free_heap=%" PRIu32 " B). Type HELP on UART0.",
             esp_get_free_heap_size());
}
