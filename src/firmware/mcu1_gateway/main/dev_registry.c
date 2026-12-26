#include <string.h>
#include "dev_registry.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "i2c_master_mgr.h"
#include "i2c_proto.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "DEV_REGISTRY";
static const char *NVS_NAMESPACE = "dev_reg";
static const char *NVS_KEY_NODES = "nodes_v1";

typedef struct {
    uint8_t count;
    dev_node_t nodes[GW_MAX_NODES];
} reg_blob_t;

static SemaphoreHandle_t s_reg_mutex = NULL;
static reg_blob_t s_reg;

static esp_err_t nvs_save_locked(void)
{
    reg_blob_t to_save = s_reg;
    /* Always persist online=false so boot re-verifies live hardware state */
    for (uint8_t i = 0U; i < to_save.count && i < GW_MAX_NODES; i++) {
        to_save.nodes[i].online = false;
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open(RW) failed: %s", esp_err_to_name(err));
        return err;
    }
    err = nvs_set_blob(h, NVS_KEY_NODES, &to_save, sizeof(to_save));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS save failed: %s", esp_err_to_name(err));
    }
    return err;
}

static esp_err_t nvs_load_locked(void)
{
    memset(&s_reg, 0, sizeof(s_reg));
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "No persisted registry yet (empty)");
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open(RO) failed: %s", esp_err_to_name(err));
        return err;
    }

    size_t required = sizeof(s_reg);
    err = nvs_get_blob(h, NVS_KEY_NODES, &s_reg, &required);
    nvs_close(h);

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        memset(&s_reg, 0, sizeof(s_reg));
        return ESP_OK;
    }
    if (err != ESP_OK || required != sizeof(s_reg) || s_reg.count > GW_MAX_NODES) {
        ESP_LOGW(TAG, "Invalid NVS blob (%s, len=%u) — resetting in RAM",
                 esp_err_to_name(err), (unsigned)required);
        memset(&s_reg, 0, sizeof(s_reg));
        return ESP_OK;
    }

    for (uint8_t i = 0U; i < s_reg.count; i++) {
        s_reg.nodes[i].online = false;
    }
    ESP_LOGI(TAG, "Loaded %u node(s) from NVS", (unsigned)s_reg.count);
    return ESP_OK;
}

static int find_index_locked(uint16_t did)
{
    for (uint8_t i = 0U; i < s_reg.count && i < GW_MAX_NODES; i++) {
        if (s_reg.nodes[i].did == did) {
            return (int)i;
        }
    }
    return -1;
}

esp_err_t dev_registry_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Erasing NVS partition (%s)", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        return err;
    }

    if (s_reg_mutex == NULL) {
        s_reg_mutex = xSemaphoreCreateMutex();
        if (s_reg_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    xSemaphoreTake(s_reg_mutex, portMAX_DELAY);
    err = nvs_load_locked();
    xSemaphoreGive(s_reg_mutex);
    return err;
}

esp_err_t dev_registry_init_dev(uint8_t i2c_addr,
                                uint16_t expected_vid,
                                uint16_t expected_did,
                                uint8_t work_mode,
                                uint8_t rx_gain,
                                bool buzzer_enabled,
                                dev_reg_err_t *out_err)
{
    if (out_err != NULL) {
        *out_err = DEV_REG_OK;
    }
    if (rx_gain > 7U) {
        rx_gain = 4U;
    }

    /* 1. Read live Identity Register (0x00) and verify VID/DID */
    i2c_identity_t id;
    esp_err_t err = i2c_master_mgr_read_identity(i2c_addr, &id);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "INIT_DEV 0x%02X failed: node offline (%s)",
                 i2c_addr, esp_err_to_name(err));
        if (out_err != NULL) {
            *out_err = DEV_REG_ERR_OFFLINE;
        }
        return err;
    }

    if (id.vid != expected_vid || id.did != expected_did) {
        ESP_LOGW(TAG, "INIT_DEV 0x%02X ID mismatch: expected %04X/%04X, got %04X/%04X",
                 i2c_addr, expected_vid, expected_did, id.vid, id.did);
        if (out_err != NULL) {
            *out_err = DEV_REG_ERR_ID_MISMATCH;
        }
        return ESP_ERR_INVALID_RESPONSE;
    }

    /* 2. Push initial reader config via I2C_CMD_RFID_SET_CFG */
    uint8_t cfg_payload[3] = {
        (work_mode == GW_NODE_MODE_ACTIVE) ? GW_NODE_MODE_ACTIVE : GW_NODE_MODE_ANSWER,
        rx_gain,
        buzzer_enabled ? 1U : 0U,
    };
    i2c_rsp_frame_t rsp;
    uint8_t retries = 0U;
    err = i2c_master_mgr_transact(i2c_addr, I2C_CMD_RFID_SET_CFG, cfg_payload, 3U, 500U,
                                  &rsp, &retries);
    if (err != ESP_OK || rsp.cmd != I2C_RSP_ACK) {
        ESP_LOGW(TAG, "INIT_DEV 0x%02X SET_CFG failed (%s)", i2c_addr, esp_err_to_name(err));
        if (out_err != NULL) {
            *out_err = DEV_REG_ERR_OFFLINE;
        }
        return (err != ESP_OK) ? err : ESP_FAIL;
    }

    /* 3. Store under registry_mutex and commit to NVS */
    xSemaphoreTake(s_reg_mutex, portMAX_DELAY);
    int idx = find_index_locked(expected_did);
    if (idx < 0) {
        if (s_reg.count >= GW_MAX_NODES) {
            xSemaphoreGive(s_reg_mutex);
            if (out_err != NULL) {
                *out_err = DEV_REG_ERR_FULL;
            }
            return ESP_ERR_NO_MEM;
        }
        idx = (int)s_reg.count;
        s_reg.count++;
    }

    s_reg.nodes[idx].did = expected_did;
    s_reg.nodes[idx].vid = expected_vid;
    s_reg.nodes[idx].i2c_addr = i2c_addr;
    s_reg.nodes[idx].work_mode = cfg_payload[0];
    s_reg.nodes[idx].rx_gain = cfg_payload[1];
    s_reg.nodes[idx].buzzer_enabled = (cfg_payload[2] != 0U);
    s_reg.nodes[idx].online = true;

    err = nvs_save_locked();
    xSemaphoreGive(s_reg_mutex);

    if (err != ESP_OK) {
        if (out_err != NULL) {
            *out_err = DEV_REG_ERR_NVS;
        }
        return err;
    }

    ESP_LOGI(TAG, "Provisioned DID=%04X (VID=%04X, ADDR=0x%02X, MODE=%s, GAIN=%u, BUZZ=%s)",
             expected_did, expected_vid, i2c_addr,
             (cfg_payload[0] == GW_NODE_MODE_ACTIVE) ? "ACTIVE" : "ANSWER",
             cfg_payload[1], cfg_payload[2] ? "ON" : "OFF");
    return ESP_OK;
}

esp_err_t dev_registry_remove_dev(uint16_t did, dev_reg_err_t *out_err)
{
    if (out_err != NULL) {
        *out_err = DEV_REG_OK;
    }

    xSemaphoreTake(s_reg_mutex, portMAX_DELAY);
    int idx = find_index_locked(did);
    if (idx < 0) {
        xSemaphoreGive(s_reg_mutex);
        if (out_err != NULL) {
            *out_err = DEV_REG_ERR_UNKNOWN_DID;
        }
        return ESP_ERR_NOT_FOUND;
    }

    for (uint8_t i = (uint8_t)idx; i + 1U < s_reg.count; i++) {
        s_reg.nodes[i] = s_reg.nodes[i + 1U];
    }
    s_reg.count--;
    memset(&s_reg.nodes[s_reg.count], 0, sizeof(dev_node_t));

    esp_err_t err = nvs_save_locked();
    xSemaphoreGive(s_reg_mutex);

    if (err != ESP_OK && out_err != NULL) {
        *out_err = DEV_REG_ERR_NVS;
    }
    return err;
}

bool dev_registry_find_by_did(uint16_t did, dev_node_t *out_node)
{
    if (s_reg_mutex == NULL) {
        return false;
    }
    xSemaphoreTake(s_reg_mutex, portMAX_DELAY);
    int idx = find_index_locked(did);
    bool found = (idx >= 0);
    if (found && out_node != NULL) {
        *out_node = s_reg.nodes[idx];
    }
    xSemaphoreGive(s_reg_mutex);
    return found;
}

size_t dev_registry_list(dev_node_t *out_nodes, size_t max_nodes)
{
    if (s_reg_mutex == NULL) {
        return 0U;
    }
    xSemaphoreTake(s_reg_mutex, portMAX_DELAY);
    size_t n = s_reg.count;
    if (out_nodes != NULL) {
        size_t copy_n = (n < max_nodes) ? n : max_nodes;
        for (size_t i = 0U; i < copy_n; i++) {
            out_nodes[i] = s_reg.nodes[i];
        }
    }
    xSemaphoreGive(s_reg_mutex);
    return n;
}

void dev_registry_set_online(uint16_t did, bool online)
{
    if (s_reg_mutex == NULL) {
        return;
    }
    xSemaphoreTake(s_reg_mutex, portMAX_DELAY);
    int idx = find_index_locked(did);
    if (idx >= 0) {
        s_reg.nodes[idx].online = online;
    }
    xSemaphoreGive(s_reg_mutex);
}

esp_err_t dev_registry_update_cfg(uint16_t did,
                                  uint8_t work_mode,
                                  uint8_t rx_gain,
                                  bool buzzer_enabled)
{
    if (s_reg_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_reg_mutex, portMAX_DELAY);
    int idx = find_index_locked(did);
    if (idx < 0) {
        xSemaphoreGive(s_reg_mutex);
        return ESP_ERR_NOT_FOUND;
    }
    s_reg.nodes[idx].work_mode = work_mode;
    s_reg.nodes[idx].rx_gain = rx_gain;
    s_reg.nodes[idx].buzzer_enabled = buzzer_enabled;
    esp_err_t err = nvs_save_locked();
    xSemaphoreGive(s_reg_mutex);
    return err;
}

const char *dev_reg_err_str(dev_reg_err_t err)
{
    switch (err) {
    case DEV_REG_OK:              return "OK";
    case DEV_REG_ERR_OFFLINE:     return "NODE_OFFLINE";
    case DEV_REG_ERR_ID_MISMATCH: return "ID_MISMATCH";
    case DEV_REG_ERR_UNKNOWN_DID: return "UNKNOWN_DID";
    case DEV_REG_ERR_FULL:        return "REGISTRY_FULL";
    case DEV_REG_ERR_NVS:         return "NVS_FAIL";
    default:                      return "EXEC_FAIL";
    }
}
