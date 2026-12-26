cmake_minimum_required(VERSION 3.16)

# Khai báo 2 tầng thư viện/driver dùng chung trong src/
# ESP-IDF sẽ tự động quét các component bên trong src/drivers/ và src/lib/
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/../../drivers"
    "${CMAKE_CURRENT_LIST_DIR}/../../lib"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(mcu2_node)
