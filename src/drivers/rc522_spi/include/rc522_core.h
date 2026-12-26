#ifndef RC522_CORE_H
#define RC522_CORE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RC522_MIFARE_BLOCK_SIZE  16U
#define RC522_MIFARE_KEY_SIZE    6U
#define RC522_UID_CL1_SIZE       4U
#define RC522_MIFARE_1K_BLOCKS   64U

/**
 * @brief Status codes for RC522 card & MIFARE operations (portable to host tests).
 */
typedef enum {
    RC522_OK = 0,
    RC522_ERR_INVALID_ARG,
    RC522_ERR_SPI,
    RC522_ERR_TIMEOUT,
    RC522_ERR_NO_TAG,
    RC522_ERR_COLLISION,
    RC522_ERR_CRC,
    RC522_ERR_AUTH_FAIL,
    RC522_ERR_PROTECTED_BLOCK,
    RC522_ERR_NACK,
    RC522_ERR_PROTOCOL
} rc522_status_t;

static inline const char *rc522_status_str(rc522_status_t st)
{
    switch (st) {
    case RC522_OK:                  return "OK";
    case RC522_ERR_INVALID_ARG:     return "ERR:INVALID_ARG";
    case RC522_ERR_SPI:             return "ERR:SPI";
    case RC522_ERR_TIMEOUT:         return "ERR:TIMEOUT";
    case RC522_ERR_NO_TAG:          return "ERR:NO_TAG";
    case RC522_ERR_COLLISION:       return "ERR:COLLISION";
    case RC522_ERR_CRC:             return "ERR:CRC";
    case RC522_ERR_AUTH_FAIL:       return "ERR:AUTH_FAIL";
    case RC522_ERR_PROTECTED_BLOCK: return "ERR:PROTECTED_BLOCK";
    case RC522_ERR_NACK:            return "ERR:NACK";
    case RC522_ERR_PROTOCOL:        return "ERR:PROTOCOL";
    default:                        return "ERR:UNKNOWN";
    }
}

/**
 * @brief Encode MFRC522 register address for SPI Write: [0 | addr(6) | 0].
 */
static inline uint8_t rc522_spi_addr_write(uint8_t reg)
{
    return (uint8_t)((reg << 1) & 0x7EU);
}

/**
 * @brief Encode MFRC522 register address for SPI Read: [1 | addr(6) | 0].
 */
static inline uint8_t rc522_spi_addr_read(uint8_t reg)
{
    return (uint8_t)(((reg << 1) & 0x7EU) | 0x80U);
}

/**
 * @brief Compute new RFCfgReg (0x26) value with RxGain (0..7) in bits [6:4].
 */
static inline uint8_t rc522_calc_rf_cfg(uint8_t current_reg_val, uint8_t gain)
{
    if (gain > 7U) {
        gain = 7U;
    }
    return (uint8_t)((current_reg_val & 0x8FU) | ((gain & 0x07U) << 4));
}

/**
 * @brief Protect Block 0 (manufacturer UID) and Sector Trailers (block % 4 == 3).
 */
static inline bool rc522_is_block_protected(uint8_t block_addr)
{
    return (block_addr == 0U) || ((block_addr % 4U) == 3U);
}

/**
 * @brief Verify ISO14443A Cascade Level 1 BCC (XOR of 4 UID bytes).
 */
static inline bool rc522_verify_uid_bcc(const uint8_t uid4[4], uint8_t bcc)
{
    return ((uint8_t)(uid4[0] ^ uid4[1] ^ uid4[2] ^ uid4[3]) == bcc);
}

#ifdef __cplusplus
}
#endif

#endif /* RC522_CORE_H */
