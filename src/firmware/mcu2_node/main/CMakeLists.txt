idf_component_register(
    SRCS "app_main.c" "rfid_worker.c" "i2c_slave_mgr.c" "local_cli.c"
    INCLUDE_DIRS "."
    REQUIRES rc522_spi circular_buffer i2c_proto esp_driver_i2c esp_driver_gpio esp_driver_uart
)
