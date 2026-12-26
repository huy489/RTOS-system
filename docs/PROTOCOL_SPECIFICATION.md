# Protocol Specification — Inter-Block Communication (`RTOS-system`)

This document defines the exact wire protocols across all three architectural boundaries of **RTOS-system**:
1. **Block 1 ↔ Block 2:** BLE GATT ASCII Protocol (`ESP32_RFID_GW`)
2. **Block 2 ↔ Block 3:** Custom Smart I2C Binary Protocol & Shared `IRQ`
3. **Block 3 ↔ RC522:** VSPI HAL & MIFARE Classic 1K Safety Rules

---

## 1. Block 1 ↔ Block 2: BLE GATT ASCII Protocol

### 1.1 GATT Profile
- **Advertising Name:** `ESP32_RFID_GW`
- **Preferred MTU:** `256` bytes | **Max Connections:** `1` (auto re-advertises immediately on disconnect, even while `ACTIVE` mode is running)
- **Primary Service UUID:** `0000ABF0-0000-1000-8000-00805F9B34FB`
- **Command Characteristic (`0xABF1`):** `0000ABF1-0000-1000-8000-00805F9B34FB` — Properties: `WRITE`, `WRITE_NO_RSP`
- **Response / Event Characteristic (`0xABF2`):** `0000ABF2-0000-1000-8000-00805F9B34FB` — Properties: `READ`, `NOTIFY` (CCCD `0x2902`)

### 1.2 ASCII Command Reference (`0xABF1` & UART0 CLI)
Commands are case-insensitive and trimmed of trailing `\r\n`.

| Command | Description | Example Response (`0xABF2` Notify) |
| :--- | :--- | :--- |
| `STATUS` | Gateway Heap, Task Stack HWMs, BLE state | `OK:STATUS:HEAP=187536B:I2C_HWM=1104:IRQ_HWM=2216:CLI_HWM=2124:BLE_HWM=896:BLE=CONN` |
| `SCAN_BUS` | Probe I2C addresses `0x20..0x2F` & read `0x00` | `SCAN:ADDR=20:VID=1A86:DID=0001` ... `OK:SCAN_BUS:COUNT=2` |
| `LIST_DEV` | List nodes registered in NVS Flash | `NODE:0001:VID=1A86:ADDR=20:ONLINE` (or `OK:LIST_DEV:COUNT=0`) |
| `INIT_DEV <ADDR> <VID> <DID> [MODE] [GAIN] [BUZZ]` | Verify `0x00` identity & persist node in NVS | `OK:INIT_DEV:0001:ADDR=20:READY` / `ERR:ID_MISMATCH` |
| `REMOVE_DEV <DID>` | Remove node from NVS Registry | `OK:REMOVE_DEV:0002` |
| `BUS_RECOVERY` | Run manual `9x SCL + STOP` bus recovery | `OK:BUS_RECOVERY` |
| `<DID>:PING` | Ping node over I2C (returns retry count) | `OK:0001:PONG:R=0` |
| `<DID>:GET_CFG` | Read reader config + Gateway filter setting | `OK:0001:MODE=ANSWER:GAIN=4:BUZZER=OFF:FILTER=0` |
| `<DID>:MODE <ANSWER\|ACTIVE>` | Set reader mode (preserves Gain & Buzzer) | `OK:0001:MODE=ACTIVE` |
| `<DID>:INV <START\|STOP>` | Start or stop continuous inventory | `OK:0001:INV=STARTED` |
| `<DID>:FILTER <0..300>` | Set per-reader UID filter cooldown in seconds | `OK:0001:FILTER=5` |
| `<DID>:GAIN <0..7>` | Set RC522 `RFCfgReg` RxGain (`18–48 dB`) | `OK:0001:GAIN=6` |
| `<DID>:BUZZER <ON\|OFF>` | Enable or disable node buzzer (`GPIO 27`) | `OK:0001:BUZZER=ON` |
| `<DID>:READ_UID` | Read 4-byte CL1 UID | `OK:0001:UID=E7164E64` |
| `<DID>:READ <0..63>` | Read 16-byte MIFARE Classic 1K block | `OK:0001:READ_B4=52544F53...` |
| `<DID>:WRITE <0..63> <TEXT>` | Write up to 16 ASCII bytes (no spaces) | `OK:0001:WRITE_OK` / `ERR:PROTECTED_BLOCK` |

### 1.3 Reader Operating Modes & Async Tag Events
- **Unsolicited Event Format:** `TAG:<DID>:UID=<HEX>`
- **Mode Semantics:**
  - **Answer Mode (`MODE ANSWER` + `INV STOP`):** Reader stays idle until an explicit `READ_UID`, `READ`, or `WRITE` command.
  - **Active Mode (`MODE ACTIVE` + `INV START` + `FILTER 0`):** Reader scans continuously and streams every read to `0xABF2`.
  - **Filter Mode (`MODE ACTIVE` + `INV START` + `FILTER <1..300>`):** Gateway applies **Fixed Cooldown + Last-UID** filtering per `<DID>`: the same UID is reported at most once every `n` seconds, while switching to a different UID reports immediately.

### 1.4 Standard Error Codes
`ERR:INVALID_CMD`, `ERR:UNKNOWN_DID`, `ERR:ID_MISMATCH`, `ERR:NODE_OFFLINE`, `ERR:NO_TAG`, `ERR:AUTH_FAIL`, `ERR:PROTECTED_BLOCK`, `ERR:CRC_ERR`, `ERR:BUSY`, `ERR:EXEC_FAIL`.

---

## 2. Block 2 ↔ Block 3: Custom Smart I2C Binary Protocol

### 2.1 Bus & Transaction Model
- **Bus Speed:** `50 kHz` Standard Mode (`3.3 kΩ` external pull-ups on `SDA`, `SCL`, `IRQ`).
- **Transaction Model:** **2-Phase Split-Transaction** (`driver/i2c_master.h` ↔ `driver/i2c_slave.h` v1, avoiding unsupported clock-stretching on original ESP32):
  1. **Phase 1 (Write):** Master writes a 1-byte register selector (`0x00`, `0x01`, `0x20`, `0x30`) or `[0x10 | Command Frame]` to the Slave's `on_recv_done` ISR → `circular_buffer`.
  2. **Settle / Wait:** `2 ms` settle (`CONFIG_FREERTOS_HZ=1000`, `1 ms/tick`) for register reads; or wait on Active-LOW Open-Drain `IRQ (GPIO 25)` / `20 ms` Status poll for `0x10` commands.
  3. **Phase 2 (Read):** Master reads fixed length (`8B` for `0x00`, `4B` for `0x01`, `32B` for `0x20`/`0x30`) followed by a `1 ms` post-read guard so the Slave cleanly re-arms `i2c_slave_receive()`.

```mermaid
sequenceDiagram
    participant M as Block 2: Gateway (50 kHz)
    participant IRQ as Shared IRQ (GPIO 25)
    participant S as Block 3: Edge Node (0x20 / 0x21)

    M->>S: Phase 1: Write [0x10 | SOF=0xAA | SEQ | CMD | LEN | PAYLOAD | CRC16]
    Note over S: on_recv_done ISR -> cbuf -> i2c_slave_task (Core 0, P6) -> rfid_worker (P5)
    S-->>IRQ: Pull IRQ LOW (Open-Drain)
    M->>IRQ: Detect IRQ == 0 (or 20 ms poll fallback)
    M->>S: Read Status Reg 0x01 (4B) -> Verify STATE == READY/ERR
    M->>S: Phase 2: Write [0x20] -> 2 ms settle -> Read 32B Response Mailbox
    Note over M: Verify SOF=0x55, SEQ, CRC16-CCITT + 1 ms post-read guard
```

### 2.2 Slave Register & Mailbox Map (`0x00..0x30`)
| Address | Name | Access | Size & Layout |
| :---: | :--- | :---: | :--- |
| `0x00` | Identity Register | R | `8B`: `[VID_H, VID_L, DID_H, DID_L, DeviceType=0x01, FwVer=0x10, Capabilities=0x03, CRC8]` |
| `0x01` | Status Register | R | `4B`: `[STATE (0=IDLE, 1=BUSY, 2=READY, 3=ERR), EVENT_PENDING (0/1), LAST_ERR, RESERVED]` |
| `0x10` | Command Mailbox | W | Binary command frame (`<= 30B`) |
| `0x20` | Response Mailbox | R | Binary response frame (`<= 31B`, fits in 32B HW FIFO) |
| `0x30` | Tag Event Mailbox | R | `I2C_EVT_TAG_REPORT (0x45)` frame when `EVENT_PENDING == 1` |

### 2.3 Binary Packet Framing (`I2C_MAX_PAYLOAD = 24B`)
All multi-byte integers (`CRC16-CCITT`, `VID`, `DID`) are big-endian.
- **Command Frame (`Master → Slave`, max `30B`):**
  `| SOF (0xAA) | SEQ (1B) | CMD (1B) | LEN (0..24) | PAYLOAD (0..24B) | CRC16-CCITT (2B) |`
- **Response / Event Frame (`Slave → Master`, max `31B`):**
  `| SOF (0x55) | SEQ (1B) | CMD (1B) | STATUS (1B) | LEN (0..24) | DATA (0..24B) | CRC16-CCITT (2B) |`
- **Integrity:**
  - `CRC8`: Polynomial `0x07`, init `0x00` (Identity Register `0x00`).
  - `CRC16-CCITT`: Polynomial `0x1021`, init `0xFFFF` computed over `[SEQ .. end of PAYLOAD/DATA]`.

### 2.4 Binary `CMD` & `error_code` Tables
| Code | Command | Payload |
| :---: | :--- | :--- |
| `0x01` | `I2C_CMD_PING` | Empty (ACK returns `0xAA` echo) |
| `0x10` | `I2C_CMD_RFID_GET_CFG` | Empty (ACK returns `[mode, rx_gain, buzzer_en]`) |
| `0x11` | `I2C_CMD_RFID_SET_CFG` | `[work_mode, rx_gain, buzzer_enabled]` (`0xFF` = preserve field) |
| `0x12` / `0x13` | `I2C_CMD_RFID_INV_START` / `STOP` | Empty |
| `0x14` | `I2C_CMD_RFID_READ_UID` | Empty (ACK returns `[uid_len, uid_bytes...]`) |
| `0x15` | `I2C_CMD_RFID_READ_BLK` | `[block_addr]` (ACK returns `16B` data) |
| `0x16` | `I2C_CMD_RFID_WRITE_BLK` | `[block_addr, data[16]]` |
| `0x45` | `I2C_EVT_TAG_REPORT` | `[uid_len, uid_bytes...]` (via `0x30`) |
| `0x80` / `0x81` | `I2C_RSP_ACK` / `I2C_RSP_NACK` | `STATUS` carries `0x00` or `error_code` |

**NACK `error_code` values:** `0x01 CRC_ERR`, `0x02 UNKNOWN_CMD`, `0x03 INVALID_LEN`, `0x04 BUSY`, `0x05 NO_TAG`, `0x06 AUTH_FAIL`, `0x07 PROTECTED_BLOCK`, `0x08 EXEC_FAIL`.

### 2.5 Reliability, Watchdog & Bus Recovery
- **Timeouts & Retries:** `500 ms` (config/ping) and `1200 ms` (MIFARE R/W). Up to **`3` retries** keeping the same `SEQ`. After `3` failed attempts, the Gateway marks only that `DID` as `OFFLINE` (`ERR:NODE_OFFLINE`) without affecting other nodes.
- **Resync & Backoff:** Master waits `170 ms` after a failed transaction before retrying so the Slave's `150 ms` Idle Watchdog resets any partial RX state.
- **I2C Bus Recovery:** Tears down `i2c_master_bus`, toggles `SCL` up to `9` pulses in Open-Drain mode until `SDA == 1`, emits a manual `STOP`, and re-initializes the bus.

---

## 3. Block 3 ↔ RC522: VSPI & MIFARE Classic 1K Safety

- **SPI Bus:** `VSPI`, `4 MHz`, SPI Mode 0 (`CPOL=0, CPHA=0`), hardware `VersionReg (0x37)` verified on boot (`0x91` / `0x92` / `0x82`).
- **RF Gain Mapping (`RFCfgReg 0x26` bits `[6:4]`):** `0..7` maps to `18..48 dB` (default `4` = `33 dB`).
- **MIFARE Classic 1K Protection:**
  - Authenticates sectors with default Key A (`FF FF FF FF FF FF`).
  - **Write Guard:** Rejects writes to **Block `0`** (manufacturer block) or any **Sector Trailer (`block % 4 == 3`)** with `I2C_ERR_PROTECTED_BLOCK` before issuing SPI commands.
  - **Crypto1 Cleanup:** Every `READ` / `WRITE` path exits through a common `cleanup:` block calling `rc522_stop_crypto1()` (`Status2Reg &= ~0x08`).
