#include <string.h>
#include "i2c_proto.h"

uint8_t i2c_crc8_calc(const uint8_t *data, size_t len)
{
    uint8_t crc = 0x00U;
    if (data == NULL) {
        return crc;
    }
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8U; b++) {
            crc = (crc & 0x80U) ? (uint8_t)((crc << 1) ^ 0x07U) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

uint16_t i2c_crc16_ccitt(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFU;
    if (data == NULL) {
        return crc;
    }
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t b = 0; b < 8U; b++) {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

void i2c_identity_encode(const i2c_identity_t *id, uint8_t out8[I2C_IDENTITY_SIZE])
{
    if (id == NULL || out8 == NULL) {
        return;
    }
    out8[0] = (uint8_t)(id->vid >> 8);
    out8[1] = (uint8_t)(id->vid & 0xFFU);
    out8[2] = (uint8_t)(id->did >> 8);
    out8[3] = (uint8_t)(id->did & 0xFFU);
    out8[4] = id->device_type;
    out8[5] = id->fw_ver;
    out8[6] = id->capabilities;
    out8[7] = i2c_crc8_calc(out8, 7U);
}

bool i2c_identity_decode(const uint8_t in8[I2C_IDENTITY_SIZE], i2c_identity_t *out_id)
{
    if (in8 == NULL || out_id == NULL) {
        return false;
    }
    if (i2c_crc8_calc(in8, 7U) != in8[7]) {
        return false;
    }
    out_id->vid = (uint16_t)(((uint16_t)in8[0] << 8) | in8[1]);
    out_id->did = (uint16_t)(((uint16_t)in8[2] << 8) | in8[3]);
    out_id->device_type = in8[4];
    out_id->fw_ver = in8[5];
    out_id->capabilities = in8[6];
    return true;
}

size_t i2c_encode_cmd(const i2c_cmd_frame_t *f, uint8_t *out_buf, size_t out_cap)
{
    if (f == NULL || out_buf == NULL || f->len > I2C_MAX_PAYLOAD) {
        return 0U;
    }
    size_t total = I2C_CMD_OVERHEAD + (size_t)f->len;
    if (out_cap < total) {
        return 0U;
    }
    out_buf[0] = I2C_SOF_CMD;
    out_buf[1] = f->seq;
    out_buf[2] = f->cmd;
    out_buf[3] = f->len;
    if (f->len > 0U) {
        memcpy(&out_buf[4], f->payload, f->len);
    }
    uint16_t crc = i2c_crc16_ccitt(out_buf, (size_t)(4U + f->len));
    out_buf[4U + f->len] = (uint8_t)(crc >> 8);
    out_buf[5U + f->len] = (uint8_t)(crc & 0xFFU);
    return total;
}

bool i2c_decode_cmd(const uint8_t *buf, size_t buf_len, i2c_cmd_frame_t *out_f)
{
    if (buf == NULL || out_f == NULL || buf_len < I2C_CMD_OVERHEAD || buf[0] != I2C_SOF_CMD) {
        return false;
    }
    uint8_t len = buf[3];
    if (len > I2C_MAX_PAYLOAD || buf_len < (I2C_CMD_OVERHEAD + (size_t)len)) {
        return false;
    }
    uint16_t expected = i2c_crc16_ccitt(buf, (size_t)(4U + len));
    uint16_t actual = (uint16_t)(((uint16_t)buf[4U + len] << 8) | buf[5U + len]);
    if (expected != actual) {
        return false;
    }
    memset(out_f, 0, sizeof(*out_f));
    out_f->seq = buf[1];
    out_f->cmd = buf[2];
    out_f->len = len;
    if (len > 0U) {
        memcpy(out_f->payload, &buf[4], len);
    }
    return true;
}

size_t i2c_encode_rsp(const i2c_rsp_frame_t *f, uint8_t *out_buf, size_t out_cap)
{
    if (f == NULL || out_buf == NULL || f->len > I2C_MAX_PAYLOAD) {
        return 0U;
    }
    size_t total = I2C_RSP_OVERHEAD + (size_t)f->len;
    if (out_cap < total) {
        return 0U;
    }
    out_buf[0] = I2C_SOF_RSP;
    out_buf[1] = f->seq;
    out_buf[2] = f->cmd;
    out_buf[3] = f->status;
    out_buf[4] = f->len;
    if (f->len > 0U) {
        memcpy(&out_buf[5], f->data, f->len);
    }
    uint16_t crc = i2c_crc16_ccitt(out_buf, (size_t)(5U + f->len));
    out_buf[5U + f->len] = (uint8_t)(crc >> 8);
    out_buf[6U + f->len] = (uint8_t)(crc & 0xFFU);
    return total;
}

bool i2c_decode_rsp(const uint8_t *buf, size_t buf_len, i2c_rsp_frame_t *out_f)
{
    if (buf == NULL || out_f == NULL || buf_len < I2C_RSP_OVERHEAD || buf[0] != I2C_SOF_RSP) {
        return false;
    }
    uint8_t len = buf[4];
    if (len > I2C_MAX_PAYLOAD || buf_len < (I2C_RSP_OVERHEAD + (size_t)len)) {
        return false;
    }
    uint16_t expected = i2c_crc16_ccitt(buf, (size_t)(5U + len));
    uint16_t actual = (uint16_t)(((uint16_t)buf[5U + len] << 8) | buf[6U + len]);
    if (expected != actual) {
        return false;
    }
    memset(out_f, 0, sizeof(*out_f));
    out_f->seq = buf[1];
    out_f->cmd = buf[2];
    out_f->status = buf[3];
    out_f->len = len;
    if (len > 0U) {
        memcpy(out_f->data, &buf[5], len);
    }
    return true;
}

const char *i2c_err_str(uint8_t err_code)
{
    switch (err_code) {
    case I2C_ERR_NONE:            return "NONE";
    case I2C_ERR_CRC:             return "CRC_ERR";
    case I2C_ERR_UNKNOWN_CMD:     return "UNKNOWN_CMD";
    case I2C_ERR_INVALID_LEN:     return "INVALID_LEN";
    case I2C_ERR_BUSY:            return "BUSY";
    case I2C_ERR_NO_TAG:          return "NO_TAG";
    case I2C_ERR_AUTH_FAIL:       return "AUTH_FAIL";
    case I2C_ERR_PROTECTED_BLOCK: return "PROTECTED_BLOCK";
    case I2C_ERR_EXEC_FAIL:       return "EXEC_FAIL";
    default:                      return "UNKNOWN_ERR";
    }
}
