#ifndef DEV_REGISTRY_H
#define DEV_REGISTRY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GW_MAX_NODES          8U
#define GW_NODE_MODE_ANSWER   0U
#define GW_NODE_MODE_ACTIVE   1U

typedef struct {
    uint16_t did;
    uint16_t vid;
    uint8_t i2c_addr;
    uint8_t work_mode;
    uint8_t rx_gain;
    bool buzzer_enabled;
    bool online;
} dev_node_t;

typedef enum {
    DEV_REG_OK = 0,
    DEV_REG_ERR_OFFLINE,
    DEV_REG_ERR_ID_MISMATCH,
    DEV_REG_ERR_UNKNOWN_DID,
    DEV_REG_ERR_FULL,
    DEV_REG_ERR_NVS,
} dev_reg_err_t;

/**
 * @brief Initialize NVS flash, registry mutex, and load persisted nodes from NVS.
 */
esp_err_t dev_registry_init(void);

/**
 * @brief Verify Identity (0x00) on I2C bus, apply initial config, and persist node to NVS.
 */
esp_err_t dev_registry_init_dev(uint8_t i2c_addr,
                                uint16_t expected_vid,
                                uint16_t expected_did,
                                uint8_t work_mode,
                                uint8_t rx_gain,
                                bool buzzer_enabled,
                                dev_reg_err_t *out_err);

/**
 * @brief Remove node by DID and commit updated registry to NVS.
 */
esp_err_t dev_registry_remove_dev(uint16_t did, dev_reg_err_t *out_err);

/**
 * @brief Lookup a registered node snapshot by DID (thread-safe).
 */
bool dev_registry_find_by_did(uint16_t did, dev_node_t *out_node);

/**
 * @brief Copy all registered nodes into out_nodes and return count (thread-safe).
 */
size_t dev_registry_list(dev_node_t *out_nodes, size_t max_nodes);

/**
 * @brief Update runtime ONLINE/OFFLINE flag for a registered DID (RAM only).
 */
void dev_registry_set_online(uint16_t did, bool online);

/**
 * @brief Update cached reader config for a registered DID and persist to NVS.
 */
esp_err_t dev_registry_update_cfg(uint16_t did,
                                  uint8_t work_mode,
                                  uint8_t rx_gain,
                                  bool buzzer_enabled);

/**
 * @brief Convert dev_reg_err_t to PRD-001 ASCII error string.
 */
const char *dev_reg_err_str(dev_reg_err_t err);

#ifdef __cplusplus
}
#endif

#endif /* DEV_REGISTRY_H */
