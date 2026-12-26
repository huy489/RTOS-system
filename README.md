# RTOS-system — Multi-Node RFID RC522 Management (BLE + Custom I2C + FreeRTOS)

A complete **3-Block** embedded + mobile system built on **ESP-IDF v5.5**, **FreeRTOS (`1000 Hz`)**, **NimBLE**, a **Custom Smart I2C Multi-Node Protocol**, **VSPI MFRC522**, and a **Kotlin + Jetpack Compose** Android client (`RTOS RFID`).

---

## 1. 3-Block System Architecture

```mermaid
flowchart LR
    B1["Block 1: Android App<br/>RTOS RFID (Kotlin + Compose)"] <-->|"BLE GATT 0xABF0<br/>0xABF1 Write / 0xABF2 Notify"| B2["Block 2: Gateway<br/>ESP32-WROOM-32E (mcu1_gateway)<br/>NimBLE + NVS + I2C Master"]
    B2 <-->|"I2C 50 kHz (SDA=21, SCL=22)<br/>+ Shared IRQ (GPIO 25, 3.3kΩ Pull-up)"| N1["Block 3A: Edge Node 1<br/>ESP32-S (0x20 / DID=0001)<br/>+ RC522 #1 (VSPI)"]
    B2 <-->|"I2C 50 kHz + Shared IRQ"| N2["Block 3B: Edge Node 2<br/>ESP32-S (0x21 / DID=0002)<br/>+ RC522 #2 (VSPI)"]
```

### Key Engineering Highlights
- **Custom Smart I2C Protocol (`50 kHz`):** 2-Phase Split-Transaction with Async Mailbox (`0x00..0x30`), `I2C_MAX_PAYLOAD = 24B` (`<= 31B` frame fitting inside ESP32's 32-byte HW FIFO), `CRC8`/`CRC16-CCITT`, `3x` retry with same `SEQ`, and `9x SCL + STOP` I2C Bus Recovery.
- **ISR-Safe & Deterministic FreeRTOS (`CONFIG_FREERTOS_HZ=1000`):**
  - `mcu2_node` (`ESP32-S`): `i2c_slave_task` pinned to **Core 0** (Priority `6` > `rfid_worker` Priority `5`), `on_recv_done` ISR pushes frames into a `portMUX_TYPE`-protected `circular_buffer` (`drop-new` on overflow) and wakes the task via `vTaskNotifyGiveFromISR()`.
  - `mcu1_gateway` (`ESP32-WROOM-32E`): Single-dispatcher `ble_notify_task` (Priority `4`) drains `s_rsp_queue` to both UART0 Console and BLE Notify `0xABF2` under `ble_conn_mutex`; `irq_event_task` (Priority `7`, `4096 B` stack) handles async `GPIO 25` tag events.
- **Custom Pure-C RC522 Driver (`src/drivers/rc522_spi`):** VSPI `4 MHz` Mode 0, `VersionReg (0x37)` self-test, `RFCfgReg (0x26)` Gain `0..7` (`18–48 dB`), CL1 4-byte UID, MIFARE Classic 1K R/W with **Block Guard** (blocks writes to Block `0` and Sector Trailers `block % 4 == 3`) and mandatory `pcd_stop_crypto1()` cleanup.
- **3 Reader Operating Modes:**
  1. **`Answer`:** Polls only on explicit `READ_UID` / `READ` / `WRITE`.
  2. **`Active` (`FILTER 0`):** Continuous real-time `TAG:<DID>:UID=...` streaming.
  3. **`Filter` (`FILTER 1..300`):** Continuous scan with Gateway-side **Fixed Cooldown + Last-UID** filtering (reports a tag once per `n` seconds; switches immediately on a different UID).
- **Dynamic Multi-Node Android Client (`src/app/android_rfid_gw`):** Material 3 Light Mode UI that dynamically generates reader tabs and tag filters from `LIST_DEV` (no hardcoded node count), with Auto-Reconnect mid-`ACTIVE` mode.

---

## 2. Hardware Pin Mapping & BOM

- **MCUs & Readers:** `1x ESP32-WROOM-32E` (Gateway), `2x ESP32-S` (Nodes `0x20`/`0001` & `0x21`/`0002`), `2x MFRC522 (RC522)` (`3.3V` ONLY), `2x Active Buzzer`, `3x 3.3 kΩ` pull-up resistors (`SDA`, `SCL`, `IRQ` to `3.3V`).
- **I2C + Shared IRQ (`Block 2 ↔ Block 3`):** `SDA = GPIO 21`, `SCL = GPIO 22`, `IRQ = GPIO 25` (Active-LOW Open-Drain), common `GND`.
- **RC522 VSPI + Buzzer (per `ESP32-S`):** `SCK = 18`, `MISO = 19`, `MOSI = 23`, `CS = 5`, `RST = 4`, `VCC = 3.3V`, `BUZZER = GPIO 27`.

---

## 3. Repository Structure

```text
.
├── README.md
├── docs/
│   └── PROTOCOL_SPECIFICATION.md   # BLE GATT & Custom I2C + SPI protocol spec
└── src/
    ├── Makefile                    # Unified build, flash, monitor & host unit tests
    ├── drivers/rc522_spi/          # Pure-C RC522 VSPI driver + host unit tests
    ├── lib/
    │   ├── circular_buffer/        # ISR-safe ring buffer (drop-new) + unit tests
    │   ├── i2c_proto/              # CRC8/CRC16-CCITT, framing <=31B + unit tests
    │   └── cmd_parser/             # Shared ASCII command parser + unit tests
    ├── firmware/
    │   ├── mcu2_node/              # Edge Node firmware (Kconfig presets node1/node2)
    │   └── mcu1_gateway/           # Gateway firmware (NimBLE + I2C Master + NVS)
    └── app/android_rfid_gw/        # Kotlin + Jetpack Compose Android app (RTOS RFID)
```

---

## 4. Quickstart (Build, Test, Flash & Run)

### Prerequisites
- **ESP-IDF `v5.5`** installed at `~/esp/esp-idf/export.sh` (or override `IDF_EXPORT=...`)
- **GCC** (for host C unit tests) & **Python 3**
- **JDK 17** + **Android SDK 34** (for building the Android `.apk`; override `JAVA_HOME_APP` / `ANDROID_HOME_APP` if installed elsewhere) + **`adb`**

### 1. Run Host C Unit Tests
```bash
cd src
make test
```

### 2. Build & Flash Edge Nodes (`ESP32-S`) & Gateway (`ESP32-WROOM-32E`)
```bash
cd src
make build-node1 && make flash-node1 PORT=/dev/ttyUSB2   # 0x20 / DID=0001
make build-node2 && make flash-node2 PORT=/dev/ttyUSB1   # 0x21 / DID=0002
make build-gw    && make flash-gw    GW_PORT=/dev/ttyUSB0
```

### 3. Build & Install Android App (`RTOS RFID`)
```bash
cd src
make build-app
adb install -r ../autogen/android_rfid_gw/app-debug.apk
```

### 4. Provision Nodes (via App `Nodes` Tab or UART0 / BLE)
```text
SCAN_BUS
INIT_DEV 20 1A86 0001 ANSWER 4 OFF
INIT_DEV 21 1A86 0002 ANSWER 4 OFF
LIST_DEV
```

For full frame layouts, GATT UUIDs, register maps, and error codes, see **[docs/PROTOCOL_SPECIFICATION.md](docs/PROTOCOL_SPECIFICATION.md)**.
