#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "ble_gatt_mgr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gw_config.h"
#include "gw_orchestrator.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "sdkconfig.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "BLE_GATT";

#define BLE_SVC_UUID_GW   0xABF0U
#define BLE_CHR_UUID_CMD  0xABF1U
#define BLE_CHR_UUID_RSP  0xABF2U
#define BLE_RX_LINE_MAX   160U
#define BLE_LAST_RSP_MAX  160U

static const ble_uuid16_t s_svc_uuid = BLE_UUID16_INIT(BLE_SVC_UUID_GW);
static const ble_uuid16_t s_chr_cmd_uuid = BLE_UUID16_INIT(BLE_CHR_UUID_CMD);
static const ble_uuid16_t s_chr_rsp_uuid = BLE_UUID16_INIT(BLE_CHR_UUID_RSP);

static SemaphoreHandle_t s_ble_conn_mutex = NULL;
static TaskHandle_t s_notify_task_handle = NULL;
static uint8_t s_own_addr_type = 0;
static bool s_is_connected = false;
static bool s_notify_enabled = false;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_rsp_val_handle = 0;
static char s_last_rsp[BLE_LAST_RSP_MAX] = "READY";
static ble_gatt_rx_cb_t s_rx_cb = NULL;

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg);
static int ble_gatt_cmd_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt, void *arg);
static int ble_gatt_rsp_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt, void *arg);

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                /* 0xABF1: Command Write / Write Without Response */
                .uuid = &s_chr_cmd_uuid.u,
                .access_cb = ble_gatt_cmd_access_cb,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                /* 0xABF2: Response / Tag Event Read + Notify (CCCD auto-created) */
                .uuid = &s_chr_rsp_uuid.u,
                .access_cb = ble_gatt_rsp_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_rsp_val_handle,
            },
            { 0 },
        },
    },
    { 0 },
};

static void trim_crlf(char *str)
{
    size_t len = strlen(str);
    while (len > 0U && (str[len - 1U] == '\r' || str[len - 1U] == '\n')) {
        str[--len] = '\0';
    }
    char *start = str;
    while (*start == '\r' || *start == '\n') {
        start++;
    }
    if (start != str) {
        memmove(str, start, strlen(start) + 1U);
    }
}

static int ble_gatt_cmd_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    uint16_t om_len = OS_MBUF_PKTLEN(ctxt->om);
    if (om_len == 0U || om_len >= BLE_RX_LINE_MAX) {
        ESP_LOGW(TAG, "BLE RX [0xABF1] invalid len=%u", (unsigned)om_len);
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    char buf[BLE_RX_LINE_MAX];
    uint16_t out_len = 0U;
    int rc = ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof(buf) - 1U, &out_len);
    if (rc != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    buf[out_len] = '\0';
    trim_crlf(buf);

    if (buf[0] == '\0') {
        return 0;
    }

    ESP_LOGI(TAG, "BLE RX [0xABF1]: %s", buf);

    if (s_rx_cb != NULL) {
        s_rx_cb(buf);
    } else {
        /* Standalone P3-T2 echo test mode when no upper-layer callback is bound */
        char echo[BLE_RX_LINE_MAX + 8U];
        snprintf(echo, sizeof(echo), "ECHO:%s", buf);
        (void)ble_gatt_mgr_notify(echo);
    }

    return 0;
}

static int ble_gatt_rsp_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    char snapshot[BLE_LAST_RSP_MAX];
    if (s_ble_conn_mutex != NULL && xSemaphoreTake(s_ble_conn_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        snprintf(snapshot, sizeof(snapshot), "%s", s_last_rsp);
        xSemaphoreGive(s_ble_conn_mutex);
    } else {
        snprintf(snapshot, sizeof(snapshot), "BUSY");
    }

    int rc = os_mbuf_append(ctxt->om, snapshot, strlen(snapshot));
    return (rc == 0) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static void ble_advertise(void)
{
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));

    /* Flags (3B) + TxPwr (3B) + Name "ESP32_RFID_GW" (15B) + UUID16 0xABF0 (4B) = 25B <= 31B */
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.tx_pwr_lvl_is_present = 1;
    fields.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;

    const char *name = CONFIG_GW_NAME;
    fields.name = (const uint8_t *)name;
    fields.name_len = (uint8_t)strlen(name);
    fields.name_is_complete = 1;

    static const ble_uuid16_t adv_uuids[] = {
        BLE_UUID16_INIT(BLE_SVC_UUID_GW),
    };
    fields.uuids16 = adv_uuids;
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_set_fields failed: rc=%d", rc);
        return;
    }

    struct ble_gap_adv_params adv_params;
    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, ble_gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_start failed: rc=%d", rc);
        return;
    }

    ESP_LOGI(TAG, "BLE advertising started: name=%s svc=0x%04X", name, (unsigned)BLE_SVC_UUID_GW);
}

static void ble_set_conn_state(bool connected, uint16_t handle, bool notify_en)
{
    if (s_ble_conn_mutex != NULL && xSemaphoreTake(s_ble_conn_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_is_connected = connected;
        s_conn_handle = handle;
        s_notify_enabled = notify_en;
        xSemaphoreGive(s_ble_conn_mutex);
    }
}

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            ble_set_conn_state(true, event->connect.conn_handle, false);
            ESP_LOGI(TAG, "BLE connected (handle=%u)", (unsigned)event->connect.conn_handle);
        } else {
            ESP_LOGW(TAG, "BLE connect failed (status=%d) -> re-advertise",
                     event->connect.status);
            ble_set_conn_state(false, BLE_HS_CONN_HANDLE_NONE, false);
            ble_advertise();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ble_set_conn_state(false, BLE_HS_CONN_HANDLE_NONE, false);
        ESP_LOGI(TAG, "BLE disconnected (reason=%d) -> auto re-advertise",
                 event->disconnect.reason);
        ble_advertise();
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        ESP_LOGI(TAG, "BLE adv complete (reason=%d) -> re-advertise",
                 event->adv_complete.reason);
        ble_advertise();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_rsp_val_handle) {
            bool en = (event->subscribe.cur_notify != 0);
            if (s_ble_conn_mutex != NULL && xSemaphoreTake(s_ble_conn_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                s_notify_enabled = en;
                xSemaphoreGive(s_ble_conn_mutex);
            }
            ESP_LOGI(TAG, "BLE CCCD [0xABF2]: notify=%s", en ? "ON" : "OFF");
        }
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "BLE MTU updated: conn_handle=%u mtu=%u",
                 (unsigned)event->mtu.conn_handle,
                 (unsigned)event->mtu.value);
        return 0;

    default:
        return 0;
    }
}

static void ble_on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE host reset: reason=%d", reason);
}

static void ble_on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_util_ensure_addr failed: rc=%d", rc);
        return;
    }

    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_id_infer_auto failed: rc=%d", rc);
        return;
    }

    uint8_t addr_val[6] = {0};
    rc = ble_hs_id_copy_addr(s_own_addr_type, addr_val, NULL);
    if (rc == 0) {
        ESP_LOGI(TAG, "BLE MAC: %02X:%02X:%02X:%02X:%02X:%02X (addr_type=%u)",
                 addr_val[5], addr_val[4], addr_val[3],
                 addr_val[2], addr_val[1], addr_val[0],
                 (unsigned)s_own_addr_type);
    }

    ble_advertise();
}

static void ble_host_task(void *param)
{
    (void)param;
    ESP_LOGI(TAG, "NimBLE host task started");
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_gatt_mgr_init(void)
{
    if (s_ble_conn_mutex == NULL) {
        s_ble_conn_mutex = xSemaphoreCreateMutex();
        if (s_ble_conn_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return err;
    }

    ble_hs_cfg.reset_cb = ble_on_reset;
    ble_hs_cfg.sync_cb = ble_on_sync;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    int rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg failed: rc=%d", rc);
        return ESP_FAIL;
    }

    rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs failed: rc=%d", rc);
        return ESP_FAIL;
    }

    rc = ble_svc_gap_device_name_set(CONFIG_GW_NAME);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_svc_gap_device_name_set failed: rc=%d", rc);
        return ESP_FAIL;
    }

    nimble_port_freertos_init(ble_host_task);
    return ESP_OK;
}

void ble_gatt_mgr_set_rx_cb(ble_gatt_rx_cb_t cb)
{
    s_rx_cb = cb;
}

bool ble_gatt_mgr_is_connected(void)
{
    bool connected = false;
    if (s_ble_conn_mutex != NULL && xSemaphoreTake(s_ble_conn_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        connected = s_is_connected;
        xSemaphoreGive(s_ble_conn_mutex);
    }
    return connected;
}

esp_err_t ble_gatt_mgr_notify(const char *msg)
{
    if (msg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    bool can_notify = false;
    uint16_t conn_handle = BLE_HS_CONN_HANDLE_NONE;

    if (s_ble_conn_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    /* Update cache and snapshot connection state, then RELEASE mutex before NimBLE call */
    if (xSemaphoreTake(s_ble_conn_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        snprintf(s_last_rsp, sizeof(s_last_rsp), "%s", msg);
        can_notify = (s_is_connected && s_notify_enabled && s_rsp_val_handle != 0);
        conn_handle = s_conn_handle;
        xSemaphoreGive(s_ble_conn_mutex);
    } else {
        return ESP_ERR_TIMEOUT;
    }

    if (!can_notify) {
        return ESP_OK;
    }

    struct os_mbuf *om = ble_hs_mbuf_from_flat(msg, strlen(msg));
    if (om == NULL) {
        return ESP_ERR_NO_MEM;
    }

    int rc = ble_gatts_notify_custom(conn_handle, s_rsp_val_handle, om);
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gatts_notify_custom failed: rc=%d", rc);
        return ESP_FAIL;
    }

    return ESP_OK;
}

static void ble_notify_task(void *arg)
{
    (void)arg;
    char msg[GW_RSP_MSG_MAX];

    ESP_LOGI(TAG, "ble_notify_task started (single rsp_queue dispatcher)");

    while (1) {
        if (gw_orchestrator_pop_rsp(msg, sizeof(msg), portMAX_DELAY)) {
            printf("%s\n", msg);
            fflush(stdout);
            (void)ble_gatt_mgr_notify(msg);
        }
    }
}

esp_err_t ble_gatt_mgr_start_notify_task(void)
{
    if (s_notify_task_handle != NULL) {
        return ESP_OK;
    }
    BaseType_t ok = xTaskCreate(ble_notify_task, "ble_notify",
                                GW_TASK_STACK_BLE_NOTIFY, NULL,
                                GW_TASK_PRIO_BLE_NOTIFY, &s_notify_task_handle);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

TaskHandle_t ble_gatt_mgr_get_notify_task_handle(void)
{
    return s_notify_task_handle;
}
