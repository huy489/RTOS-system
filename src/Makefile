SHELL := /bin/bash

IDF_EXPORT ?= $(HOME)/esp/esp-idf/export.sh
PORT       ?= /dev/ttyUSB0
GW_PORT    ?= /dev/ttyUSB0

AUTOGEN_DIR := $(abspath $(CURDIR)/../autogen)
MCU1_DIR    := $(abspath $(CURDIR)/firmware/mcu1_gateway)
GW_OUT      := $(AUTOGEN_DIR)/mcu1_gateway
MCU2_DIR    := $(abspath $(CURDIR)/firmware/mcu2_node)
NODE1_OUT   := $(AUTOGEN_DIR)/mcu2_node1
NODE2_OUT   := $(AUTOGEN_DIR)/mcu2_node2
APP_DIR     := $(abspath $(CURDIR)/app/android_rfid_gw)
APP_OUT     := $(AUTOGEN_DIR)/android_rfid_gw
JAVA_HOME_APP    ?= $(HOME)/.local/jdk-17
ANDROID_HOME_APP ?= $(HOME)/Android/Sdk

define idf_gw
	@mkdir -p $(GW_OUT)
	@source $(IDF_EXPORT) >/dev/null && cd $(MCU1_DIR) && \
		idf.py -B $(GW_OUT)/build \
		       -D SDKCONFIG=$(GW_OUT)/sdkconfig \
		       -D SDKCONFIG_DEFAULTS="sdkconfig.defaults" \
		       $(1)
endef

define idf_node
	@mkdir -p $(1)
	@source $(IDF_EXPORT) >/dev/null && cd $(MCU2_DIR) && \
		idf.py -B $(1)/build \
		       -D SDKCONFIG=$(1)/sdkconfig \
		       -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;$(2)" \
		       $(3)
endef

.PHONY: help build-gw flash-gw monitor-gw menuconfig-gw \
        build-node1 flash-node1 monitor-node1 menuconfig-node1 \
        build-node2 flash-node2 monitor-node2 menuconfig-node2 build-app test clean

help:
	@echo "=== RTOS-system Build & Test Commands ==="
	@echo "  make build-gw         - Build mcu1_gateway -> autogen/mcu1_gateway/"
	@echo "  make flash-gw         - Flash Gateway qua $(GW_PORT)"
	@echo "  make monitor-gw       - Mo UART0 monitor Gateway ($(GW_PORT))"
	@echo "  make menuconfig-gw    - Mo menuconfig cho Gateway"
	@echo "  make build-node1      - Build mcu2_node cho Board #1 (0x20 / 0001) -> autogen/mcu2_node1/"
	@echo "  make flash-node1      - Flash Board #1 qua $(PORT)"
	@echo "  make monitor-node1    - Mo UART0 monitor Board #1 ($(PORT))"
	@echo "  make menuconfig-node1 - Mo menuconfig cho Board #1"
	@echo "  make build-node2      - Build mcu2_node cho Board #2 (0x21 / 0002) -> autogen/mcu2_node2/"
	@echo "  make flash-node2      - Flash Board #2 qua $(PORT)"
	@echo "  make monitor-node2    - Mo UART0 monitor Board #2 ($(PORT))"
	@echo "  make menuconfig-node2 - Mo menuconfig cho Board #2"
	@echo "  make build-app        - Build Android APK -> autogen/android_rfid_gw/app-debug.apk"
	@echo "  make test             - Chay Host Unit Tests (gcc)"
	@echo "  make clean            - Xoa toan bo thu muc autogen/"

build-gw:
	$(call idf_gw,build)

flash-gw:
	$(call idf_gw,-p $(GW_PORT) flash)

monitor-gw:
	$(call idf_gw,-p $(GW_PORT) monitor)

menuconfig-gw:
	$(call idf_gw,menuconfig)

build-node1:
	$(call idf_node,$(NODE1_OUT),sdkconfig.defaults.node1,build)

flash-node1:
	$(call idf_node,$(NODE1_OUT),sdkconfig.defaults.node1,-p $(PORT) flash)

monitor-node1:
	$(call idf_node,$(NODE1_OUT),sdkconfig.defaults.node1,-p $(PORT) monitor)

menuconfig-node1:
	$(call idf_node,$(NODE1_OUT),sdkconfig.defaults.node1,menuconfig)

build-node2:
	$(call idf_node,$(NODE2_OUT),sdkconfig.defaults.node2,build)

flash-node2:
	$(call idf_node,$(NODE2_OUT),sdkconfig.defaults.node2,-p $(PORT) flash)

monitor-node2:
	$(call idf_node,$(NODE2_OUT),sdkconfig.defaults.node2,-p $(PORT) monitor)

menuconfig-node2:
	$(call idf_node,$(NODE2_OUT),sdkconfig.defaults.node2,menuconfig)

build-app:
	@mkdir -p $(APP_OUT)
	@cd $(APP_DIR) && JAVA_HOME=$(JAVA_HOME_APP) ANDROID_HOME=$(ANDROID_HOME_APP) ./gradlew assembleDebug
	@cp $(APP_DIR)/app/build/outputs/apk/debug/app-debug.apk $(APP_OUT)/app-debug.apk
	@ls -lh $(APP_OUT)/app-debug.apk

test:
	@mkdir -p $(AUTOGEN_DIR)/tests
	gcc -std=c11 -Wall -Wextra -Werror -O2 \
		-I$(CURDIR)/drivers/rc522_spi/include \
		$(CURDIR)/drivers/rc522_spi/test/test_rc522_core.c \
		-o $(AUTOGEN_DIR)/tests/test_rc522_core
	$(AUTOGEN_DIR)/tests/test_rc522_core
	gcc -std=c11 -Wall -Wextra -Werror -O2 \
		-I$(CURDIR)/lib/circular_buffer/include \
		$(CURDIR)/lib/circular_buffer/src/circular_buffer.c \
		$(CURDIR)/lib/circular_buffer/test/test_circular_buffer.c \
		-o $(AUTOGEN_DIR)/tests/test_circular_buffer
	$(AUTOGEN_DIR)/tests/test_circular_buffer
	gcc -std=c11 -Wall -Wextra -Werror -O2 \
		-I$(CURDIR)/lib/i2c_proto/include \
		$(CURDIR)/lib/i2c_proto/src/i2c_proto.c \
		$(CURDIR)/lib/i2c_proto/test/test_i2c_proto.c \
		-o $(AUTOGEN_DIR)/tests/test_i2c_proto
	$(AUTOGEN_DIR)/tests/test_i2c_proto
	gcc -std=c11 -Wall -Wextra -Werror -O2 \
		-I$(CURDIR)/lib/cmd_parser/include \
		$(CURDIR)/lib/cmd_parser/src/cmd_parser.c \
		$(CURDIR)/lib/cmd_parser/test/test_cmd_parser.c \
		-o $(AUTOGEN_DIR)/tests/test_cmd_parser
	$(AUTOGEN_DIR)/tests/test_cmd_parser

clean:
	rm -rf $(AUTOGEN_DIR)
