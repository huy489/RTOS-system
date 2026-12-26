#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "i2c_proto.h"

int main(void)
{
    printf("=== Host Unit Test: i2c_proto (MAX_PAYLOAD=24B, CRC8/CRC16) ===\n");

    /* 1. Identity Register 0x00 + CRC8 */
    i2c_identity_t id_in = {
        .vid = 0x1A86U,
        .did = 0x0001U,
        .device_type = I2C_DEV_TYPE_RC522,
        .fw_ver = I2C_FW_VER_V1_0,
        .capabilities = (I2C_CAP_ACTIVE_MODE | I2C_CAP_MIFARE_RW),
    };
    uint8_t id_raw[I2C_IDENTITY_SIZE] = {0};
    i2c_identity_encode(&id_in, id_raw);

    i2c_identity_t id_out = {0};
    assert(i2c_identity_decode(id_raw, &id_out) == true);
    assert(id_out.vid == 0x1A86U && id_out.did == 0x0001U);
    assert(id_out.device_type == I2C_DEV_TYPE_RC522);

    id_raw[3] ^= 0x01U; /* Corrupt 1 bit in DID */
    assert(i2c_identity_decode(id_raw, &id_out) == false);

    /* 2. Command Frame: PING & WRITE_BLOCK (17B payload -> 23B frame <= 30B) */
    i2c_cmd_frame_t cmd = { .seq = 0x2AU, .cmd = I2C_CMD_RFID_WRITE_BLK, .len = 17U };
    cmd.payload[0] = 4U;
    memcpy(&cmd.payload[1], "RTOS_P1T6_OK_001", 16U);

    uint8_t wire[I2C_MAILBOX_READ_SIZE] = {0};
    size_t n = i2c_encode_cmd(&cmd, wire, sizeof(wire));
    assert(n == 23U && n <= I2C_MAX_CMD_FRAME_SIZE);

    i2c_cmd_frame_t cmd_dec = {0};
    assert(i2c_decode_cmd(wire, n, &cmd_dec) == true);
    assert(cmd_dec.seq == 0x2AU && cmd_dec.cmd == I2C_CMD_RFID_WRITE_BLK && cmd_dec.len == 17U);
    assert(memcmp(cmd_dec.payload, cmd.payload, 17U) == 0);

    /* 3. Response Frame: Max payload 24B -> 31B frame (fits 32B HW FIFO!) */
    i2c_rsp_frame_t rsp = { .seq = 0x2AU, .cmd = I2C_RSP_ACK, .status = I2C_ERR_NONE, .len = 24U };
    memset(rsp.data, 0x5AU, 24U);
    memset(wire, 0xFF, sizeof(wire)); /* Simulate trailing garbage in 32B fixed read */
    n = i2c_encode_rsp(&rsp, wire, sizeof(wire));
    assert(n == 31U && n == I2C_MAX_RSP_FRAME_SIZE && n < I2C_MAILBOX_READ_SIZE);

    i2c_rsp_frame_t rsp_dec = {0};
    assert(i2c_decode_rsp(wire, I2C_MAILBOX_READ_SIZE, &rsp_dec) == true);
    assert(rsp_dec.seq == 0x2AU && rsp_dec.cmd == I2C_RSP_ACK && rsp_dec.len == 24U);
    assert(rsp_dec.data[23] == 0x5AU);

    /* 4. Boundary rejection (len = 25 > 24, out_cap too small) */
    cmd.len = 25U;
    assert(i2c_encode_cmd(&cmd, wire, sizeof(wire)) == 0U);
    rsp.len = 25U;
    assert(i2c_encode_rsp(&rsp, wire, sizeof(wire)) == 0U);
    cmd.len = 4U;
    assert(i2c_encode_cmd(&cmd, wire, 5U) == 0U);

    /* 5. AC-04: 1-bit CRC16 fault-injection & invalid SOF */
    cmd.len = 0U;
    cmd.cmd = I2C_CMD_PING;
    n = i2c_encode_cmd(&cmd, wire, sizeof(wire));
    assert(n == 6U);
    wire[n - 1U] ^= 0x01U; /* Flip 1 bit in CRC16 */
    assert(i2c_decode_cmd(wire, n, &cmd_dec) == false);
    wire[n - 1U] ^= 0x01U;
    wire[0] = 0x99U;       /* Wrong SOF */
    assert(i2c_decode_cmd(wire, n, &cmd_dec) == false);

    rsp.len = 1U;
    rsp.data[0] = 0xAAU;
    n = i2c_encode_rsp(&rsp, wire, sizeof(wire));
    wire[n - 2U] ^= 0x80U;
    assert(i2c_decode_rsp(wire, n, &rsp_dec) == false);

    printf("[PASS] All i2c_proto tests passed (max CMD=%uB, max RSP=%uB <= 32B HW FIFO)\n",
           I2C_MAX_CMD_FRAME_SIZE, I2C_MAX_RSP_FRAME_SIZE);
    return 0;
}
