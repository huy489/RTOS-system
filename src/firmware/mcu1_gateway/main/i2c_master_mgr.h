#ifndef I2C_MASTER_MGR_H
#define I2C_MASTER_MGR_H

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "i2c_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize I2C Master bus (100 kHz Standard Mode), IRQ input GPIO, and bus mutex.
 */
esp_err_t i2c_master_mgr_init(void);

/**
 * @brief Recover a stuck I2C bus (9x SCL Open-Drain pulses + manual STOP) and re-init bus.
 */
esp_err_t i2c_master_mgr_bus_recovery(void);

/**
 * @brief Scan 7-bit I2C addresses (0x08..0x77) and store responding addresses in out_addrs.
 */
size_t i2c_master_mgr_scan_bus(uint8_t *out_addrs, size_t max_addrs);

/**
 * @brief Read and CRC8-verify Identity Register (0x00, 8 bytes) from a slave node.
 */
esp_err_t i2c_master_mgr_read_identity(uint8_t addr, i2c_identity_t *out_id);

/**
 * @brief Read Status Register (0x01, 4 bytes) from a slave node.
 */
esp_err_t i2c_master_mgr_read_status(uint8_t addr, uint8_t out_status[I2C_STATUS_SIZE]);

/**
 * @brief Read Tag Event Mailbox (0x30, 32 bytes) from a slave node and decode frame.
 */
esp_err_t i2c_master_mgr_read_event(uint8_t addr, i2c_rsp_frame_t *out_evt);

/**
 * @brief Execute 2-Phase Split-Transaction command with up to 3x retry (preserving SEQ).
 */
esp_err_t i2c_master_mgr_transact(uint8_t addr,
                                  uint8_t cmd,
                                  const uint8_t *payload,
                                  uint8_t len,
                                  uint32_t timeout_ms,
                                  i2c_rsp_frame_t *out_rsp,
                                  uint8_t *out_retries_used);

#ifdef __cplusplus
}
#endif

#endif /* I2C_MASTER_MGR_H */
