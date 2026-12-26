idf_component_register(
    SRCS "app_main.c" "i2c_master_mgr.c" "dev_registry.c" "gw_orchestrator.c" "uart_cli.c" "ble_gatt_mgr.c"
    INCLUDE_DIRS "."
    REQUIRES i2c_proto cmd_parser esp_driver_i2c esp_driver_gpio esp_driver_uart esp_timer nvs_flash bt
)
