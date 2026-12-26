cmake_minimum_required(VERSION 3.16)

# Chỉ link tầng src/lib/ (i2c_proto, circular_buffer, ...); không link src/drivers/rc522_spi
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/../../lib"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(mcu1_gateway)
