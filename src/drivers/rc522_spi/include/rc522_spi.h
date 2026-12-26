#ifndef RC522_SPI_H
#define RC522_SPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "driver/spi_master.h"
#include "esp_err.h"
#include "rc522_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * MFRC522 Register Map (Datasheet Section 9)
 * ============================================================================ */
#define RC522_REG_COMMAND       0x01U  /* Starts and stops command execution */
#define RC522_REG_COM_IEN       0x02U  /* Interrupt enable control */
#define RC522_REG_COM_IRQ       0x04U  /* Interrupt request bits */
#define RC522_REG_DIV_IRQ       0x05U  /* CRC / MFIN interrupt request bits */
#define RC522_REG_ERROR         0x06U  /* Error flags of last command */
#define RC522_REG_STATUS2       0x08U  /* Receiver/transmitter status (MFCrypto1On) */
#define RC522_REG_FIFO_DATA     0x09U  /* 64-byte FIFO input/output */
#define RC522_REG_FIFO_LEVEL    0x0AU  /* Number of bytes stored in FIFO */
#define RC522_REG_CONTROL       0x0CU  /* Miscellaneous control (RxLastBits) */
#define RC522_REG_BIT_FRAMING   0x0DU  /* Bit-oriented frame adjustments */
#define RC522_REG_COLL          0x0EU  /* Bit position of first collision */
#define RC522_REG_MODE          0x11U  /* General modes for transmitting/receiving */
#define RC522_REG_TX_CONTROL    0x14U  /* Controls antenna driver pins TX1 and TX2 */
#define RC522_REG_TX_ASK        0x15U  /* Controls 100% ASK modulation */
#define RC522_REG_CRC_RES_H     0x21U  /* MSB of CRC calculation */
#define RC522_REG_CRC_RES_L     0x22U  /* LSB of CRC calculation */
#define RC522_REG_RF_CFG        0x26U  /* Receiver gain configuration (bits [6:4]) */
#define RC522_REG_T_MODE        0x2AU  /* Internal timer settings */
#define RC522_REG_T_PRESCALER   0x2BU  /* Timer prescaler low byte */
#define RC522_REG_T_RELOAD_H    0x2CU  /* 16-bit timer reload value (high) */
#define RC522_REG_T_RELOAD_L    0x2DU  /* 16-bit timer reload value (low) */
#define RC522_REG_VERSION       0x37U  /* Silicon version (0x91=v1.0, 0x92=v2.0) */

/* ============================================================================
 * MFRC522 PCD Commands & ISO14443A / MIFARE PICC Commands
 * ============================================================================ */
#define RC522_PCD_IDLE          0x00U  /* No action, cancels current command */
#define RC522_PCD_CALC_CRC      0x03U  /* Activates CRC coprocessor */
#define RC522_PCD_TRANSCEIVE    0x0CU  /* Transmits FIFO data and activates receiver */
#define RC522_PCD_MF_AUTHENT    0x0EU  /* Performs MIFARE Classic authentication */
#define RC522_PCD_SOFT_RESET    0x0FU  /* Resets the MFRC522 */

#define RC522_PICC_REQA         0x26U  /* Request command, Type A (7-bit, IDLE only) */
#define RC522_PICC_WUPA         0x52U  /* Wake-Up command, Type A (7-bit, wakes IDLE & HALT) */
#define RC522_PICC_SEL_CL1      0x93U  /* Anti-collision / Select Cascade Level 1 */
#define RC522_PICC_MF_AUTH_KEY_A 0x60U /* MIFARE Authenticate with Key A */
#define RC522_PICC_MF_READ      0x30U  /* MIFARE Read 16-byte block */
#define RC522_PICC_MF_WRITE     0xA0U  /* MIFARE Write 16-byte block */
#define RC522_PICC_HLTA         0x50U  /* Halt Type A */

/* Expected Silicon Version Values */
#define RC522_VERSION_1_0       0x91U
#define RC522_VERSION_2_0       0x92U
#define RC522_VERSION_CLONE     0x88U

/* ============================================================================
 * Driver Configuration & Opaque Handle
 * ============================================================================ */
typedef struct {
    spi_host_device_t spi_host;
    int pin_sck;
    int pin_miso;
    int pin_mosi;
    int pin_cs;
    int pin_rst;
    int clock_hz;
    uint8_t default_rx_gain;
} rc522_config_t;

typedef struct rc522_dev *rc522_handle_t;

/* ============================================================================
 * Public API — P1-T3 (VSPI HAL, Reset, VersionReg, RFCfgReg)
 * ============================================================================ */
esp_err_t rc522_init(const rc522_config_t *config, rc522_handle_t *out_handle);
esp_err_t rc522_deinit(rc522_handle_t handle);
esp_err_t rc522_read_reg(rc522_handle_t handle, uint8_t reg, uint8_t *out_val);
esp_err_t rc522_write_reg(rc522_handle_t handle, uint8_t reg, uint8_t val);
esp_err_t rc522_set_bitmask(rc522_handle_t handle, uint8_t reg, uint8_t mask);
esp_err_t rc522_clear_bitmask(rc522_handle_t handle, uint8_t reg, uint8_t mask);
esp_err_t rc522_get_version(rc522_handle_t handle, uint8_t *out_version);
esp_err_t rc522_set_rx_gain(rc522_handle_t handle, uint8_t gain);
esp_err_t rc522_get_rx_gain(rc522_handle_t handle, uint8_t *out_gain);
esp_err_t rc522_antenna_on(rc522_handle_t handle);
esp_err_t rc522_antenna_off(rc522_handle_t handle);

/* ============================================================================
 * Public API — P1-T4 (CL1 UID Discovery, MIFARE Classic 1K R/W & Cleanup)
 * ============================================================================ */

/**
 * @brief Clear MFCrypto1On bit in Status2Reg (0x08) after MIFARE session.
 */
esp_err_t rc522_stop_crypto1(rc522_handle_t handle);

/**
 * @brief Send HLTA (0x50 0x00 + CRC) to put active PICC into HALT state.
 */
rc522_status_t rc522_picc_halt_a(rc522_handle_t handle);

/**
 * @brief Discover and select a CL1 (4-byte UID) ISO14443A tag.
 */
rc522_status_t rc522_read_uid(rc522_handle_t handle, uint8_t out_uid4[4], uint8_t *out_sak);

/**
 * @brief Authenticate and read 16 bytes from a MIFARE Classic 1K block (0..63).
 */
rc522_status_t rc522_mifare_read_block(rc522_handle_t handle, uint8_t block_addr,
                                       const uint8_t key_a[6], uint8_t out_data16[16]);

/**
 * @brief Authenticate and write 16 bytes to a safe MIFARE Classic 1K block.
 *        Rejects Block 0 and Sector Trailers (block % 4 == 3) with RC522_ERR_PROTECTED_BLOCK.
 */
rc522_status_t rc522_mifare_write_block(rc522_handle_t handle, uint8_t block_addr,
                                        const uint8_t key_a[6], const uint8_t data16[16]);

#ifdef __cplusplus
}
#endif

#endif /* RC522_SPI_H */
