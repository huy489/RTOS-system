#ifndef I2C_PROTO_H
#define I2C_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Framing Constants (Locked to 32B ESP32 I2C Hardware FIFO per CONSENSUS-001)
 * ============================================================================ */
#define I2C_SOF_CMD             0xAAU
#define I2C_SOF_RSP             0x55U

#define I2C_MAX_PAYLOAD         24U
#define I2C_CMD_OVERHEAD        6U   /* SOF + SEQ + CMD + LEN + CRC16(2) */
#define I2C_RSP_OVERHEAD        7U   /* SOF + SEQ + CMD + STATUS + LEN + CRC16(2) */
#define I2C_MAX_CMD_FRAME_SIZE  (I2C_CMD_OVERHEAD + I2C_MAX_PAYLOAD)  /* 30B */
#define I2C_MAX_RSP_FRAME_SIZE  (I2C_RSP_OVERHEAD + I2C_MAX_PAYLOAD)  /* 31B */
#define I2C_MAILBOX_READ_SIZE   32U  /* Fixed-length Phase 2 read from 0x20/0x30 */

#define I2C_IDENTITY_SIZE       8U
#define I2C_STATUS_SIZE         4U

/* ============================================================================
 * Register / Mailbox Map on Block 3 (MCU2 Slave)
 * ============================================================================ */
#define I2C_REG_IDENTITY        0x00U  /* Read  8B: VID, DID, Type, FwVer, Cap, CRC8 */
#define I2C_REG_STATUS          0x01U  /* Read  4B: STATE, EVENT_PENDING, LAST_ERR, RSVD */
#define I2C_REG_CMD_MAILBOX     0x10U  /* Write <=30B command frame */
#define I2C_REG_RSP_MAILBOX     0x20U  /* Read  32B fixed response mailbox */
#define I2C_REG_EVT_MAILBOX     0x30U  /* Read  32B fixed tag event mailbox */

/* Slave States (Reg 0x01 byte 0) */
#define I2C_SLAVE_STATE_IDLE    0x00U
#define I2C_SLAVE_STATE_BUSY    0x01U
#define I2C_SLAVE_STATE_READY   0x02U
#define I2C_SLAVE_STATE_ERR     0x03U

/* Identity Metadata */
#define I2C_DEV_TYPE_RC522      0x01U
#define I2C_FW_VER_V1_0         0x10U
#define I2C_CAP_ACTIVE_MODE     0x01U
#define I2C_CAP_MIFARE_RW       0x02U

/* Command & Response Opcodes */
#define I2C_CMD_PING            0x01U
#define I2C_CMD_RFID_GET_CFG    0x10U
#define I2C_CMD_RFID_SET_CFG    0x11U  /* [work_mode, rx_gain, buzzer_enabled] */
#define I2C_CMD_RFID_INV_START  0x12U
#define I2C_CMD_RFID_INV_STOP   0x13U
#define I2C_CMD_RFID_READ_UID   0x14U
#define I2C_CMD_RFID_READ_BLK   0x15U  /* [block_addr] */
#define I2C_CMD_RFID_WRITE_BLK  0x16U  /* [block_addr, data[16]] */
#define I2C_EVT_TAG_REPORT      0x45U  /* [uid_len, uid_bytes...] */
#define I2C_RSP_ACK             0x80U
#define I2C_RSP_NACK            0x81U

/* Error / Status Codes */
#define I2C_ERR_NONE            0x00U
#define I2C_ERR_CRC             0x01U
#define I2C_ERR_UNKNOWN_CMD     0x02U
#define I2C_ERR_INVALID_LEN     0x03U
#define I2C_ERR_BUSY            0x04U
#define I2C_ERR_NO_TAG          0x05U
#define I2C_ERR_AUTH_FAIL       0x06U
#define I2C_ERR_PROTECTED_BLOCK 0x07U
#define I2C_ERR_EXEC_FAIL       0x08U

/* ============================================================================
 * Protocol Structures
 * ============================================================================ */
typedef struct {
    uint16_t vid;
    uint16_t did;
    uint8_t device_type;
    uint8_t fw_ver;
    uint8_t capabilities;
} i2c_identity_t;

typedef struct {
    uint8_t seq;
    uint8_t cmd;
    uint8_t len;
    uint8_t payload[I2C_MAX_PAYLOAD];
} i2c_cmd_frame_t;

typedef struct {
    uint8_t seq;
    uint8_t cmd;
    uint8_t status;
    uint8_t len;
    uint8_t data[I2C_MAX_PAYLOAD];
} i2c_rsp_frame_t;

/* ============================================================================
 * Public API (Pure C — shared by mcu1_gateway, mcu2_node, and host tests)
 * ============================================================================ */
uint8_t i2c_crc8_calc(const uint8_t *data, size_t len);
uint16_t i2c_crc16_ccitt(const uint8_t *data, size_t len);

void i2c_identity_encode(const i2c_identity_t *id, uint8_t out8[I2C_IDENTITY_SIZE]);
bool i2c_identity_decode(const uint8_t in8[I2C_IDENTITY_SIZE], i2c_identity_t *out_id);

size_t i2c_encode_cmd(const i2c_cmd_frame_t *f, uint8_t *out_buf, size_t out_cap);
bool i2c_decode_cmd(const uint8_t *buf, size_t buf_len, i2c_cmd_frame_t *out_f);

size_t i2c_encode_rsp(const i2c_rsp_frame_t *f, uint8_t *out_buf, size_t out_cap);
bool i2c_decode_rsp(const uint8_t *buf, size_t buf_len, i2c_rsp_frame_t *out_f);

const char *i2c_err_str(uint8_t err_code);

#ifdef __cplusplus
}
#endif

#endif /* I2C_PROTO_H */
