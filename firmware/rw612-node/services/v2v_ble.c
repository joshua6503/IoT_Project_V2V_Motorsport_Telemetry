/**
 * @file v2v_ble.c
 * @brief V2V over BLE advertising, RW612 / EdgeFast Bluetooth. See v2v_ble.h.
 *
 * SDK facts used (paths under C:\nxp\SDK_RW612, SDK 26.06.00; cross-checked in docs/ble-v2v-plan.md section 1):
 *  - bt_enable(), bt_le_adv_start/update_data/stop(), bt_le_scan_start/stop(), BT_LE_ADV_PARAM, BT_LE_SCAN_PARAM:
 *    middleware/edgefast_bluetooth/include/bluetooth/bluetooth.h:226, 1159, 1175, 1185, 2297, 2307, 909, 2198.
 *  - Non-connectable advertising with the identity address, as in the SDK beacon example
 *    (BT_LE_ADV_NCONN_IDENTITY, bluetooth.h:972; boards/frdmrw612/edgefast_bluetooth_examples/peripheral_beacon/beacon.c).
 *  - Passive scan WITHOUT duplicate filtering (BT_LE_SCAN_OPT_NONE, bluetooth.h:2026): a burst repeats the same
 *    packet from the same address, and a later alert from that address must not be filtered by the controller.
 *  - bt_rand(): include/bluetooth/crypto.h:39.
 *  - Start order next to Wi-Fi: wlan_init/wlan_start, then ~1500 ms, then the BLE controller
 *    (coex_examples/coex_wifi_edgefast/controller_coex_nxp.c:429-438).
 */
#include "v2v_ble.h"

#include <string.h>

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

#include <bluetooth/bluetooth.h>
#include <bluetooth/crypto.h>
#include <bluetooth/gap.h>
#include <bluetooth/hci.h>
#include <errno.h>
#include "bt_ble_settings.h" /* settings_load() */
#include "psa/crypto.h" /* psa_crypto_init(): the coex example calls it in hardware_init.c before BLE */

#include "app_config_mp2.h"
#include "board_io.h" /* board_log() only */
#include "v2v_adv.h"

/* Radio parameters from the contract (target, to validate). Advertising and scan units: 0.625 ms. */
#define ADV_MIN_UNITS   ((V2V_BLE_ADV_INTERVAL_MIN_MS * 8u) / 5u)
#define ADV_MAX_UNITS   ((V2V_BLE_ADV_INTERVAL_MAX_MS * 8u) / 5u)
#define SCAN_INT_UNITS  ((APP_BLE_SCAN_INTERVAL_MS * 8u) / 5u)
#define SCAN_WIN_UNITS  ((APP_BLE_SCAN_WINDOW_MS * 8u) / 5u)

#define EVQ_LEN  12u /* scan callback + sense task -> v2v_ble task */
#define RXQ_LEN  4u  /* v2v_ble task -> sense task (already de-duplicated) */

typedef enum
{
    EV_TX = 1,
    EV_RX = 2
} ev_kind_t;

typedef struct
{
    ev_kind_t kind;
    v2v_packet_t pkt; /* EV_RX: received packet */
    int8_t rssi;      /* EV_RX */
    uint8_t clear;    /* EV_TX */
    uint8_t type;     /* EV_TX */
    uint8_t sev;      /* EV_TX */
    uint32_t ts_ms;   /* EV_TX */
} ble_ev_t;

static QueueHandle_t s_evq;
static QueueHandle_t s_rxq;
static volatile bool s_wifi_started;
static volatile bool s_ready;
static uint16_t s_node_id;
static v2v_adv_tx_t s_tx;               /* v2v_ble task only */
static alert_cmd_dedupe_t s_dedupe;     /* v2v_ble task only */
static volatile v2v_ble_stats_t s_st;   /* single writer per field (see v2v_ble_stats_t) */

static const char *type_name(uint8_t t)
{
    switch (t)
    {
        case V2V_ALERT_MANUAL:
            return "manual";
        case V2V_ALERT_HARD_BRAKE:
            return "hard_brake";
        case V2V_ALERT_OBSTACLE:
            return "obstacle";
        case V2V_ALERT_OVERTEMP:
            return "overtemp";
        default:
            return "none";
    }
}

static const char *sev_name(uint8_t s)
{
    return (s == V2V_SEVERITY_CRITICAL) ? "critical" : (s == V2V_SEVERITY_WARNING) ? "warning" : "info";
}

/* ------------------------------------------------------------------------- */
/* Scan callback: EdgeFast RX context. Screen and queue only; no print, no block. */
/* ------------------------------------------------------------------------- */
static void scan_cb(const bt_addr_le_t *addr, int8_t rssi, uint8_t adv_type, struct net_buf_simple *buf)
{
    (void)addr;
    (void)adv_type;
    if ((buf == NULL) || (buf->data == NULL))
    {
        return;
    }
    ble_ev_t ev;
    (void)memset(&ev, 0, sizeof ev);
    v2v_adv_status_t st = v2v_adv_find(buf->data, buf->len, &ev.pkt);
    if ((st == V2V_ADV_ERR_NO_MFR) || (st == V2V_ADV_ERR_COMPANY) || (st == V2V_ADV_ERR_ARG))
    {
        return; /* somebody else's advertisement: the normal case, not counted */
    }
    if (st != V2V_ADV_OK)
    {
        s_st.bad++;
        return;
    }
    ev.kind = EV_RX;
    ev.rssi = rssi;
    if (xQueueSend(s_evq, &ev, 0) != pdTRUE)
    {
        s_st.rx_drop++;
    }
}

/* ------------------------------------------------------------------------- */
/* v2v_ble task                                                              */
/* ------------------------------------------------------------------------- */
static bool s_advertising;
static uint8_t s_mfr[V2V_BLE_MFR_LEN]; /* company ID + packet; referenced by s_ad while advertising */
static struct bt_data s_ad[2]; /* manufacturer element, then the Complete Local Name (ble-adv.md v0.3) */

static void adv_set(const v2v_packet_t *pkt)
{
    uint8_t el[V2V_BLE_AD_LEN];
    if (v2v_adv_encode(pkt, el, sizeof el) != V2V_BLE_AD_LEN)
    {
        s_st.adv_err++;
        return;
    }
    (void)memcpy(s_mfr, &el[2], sizeof s_mfr); /* skip the AD length and type bytes: bt_data adds them */
    s_ad[0].type     = BT_DATA_MANUFACTURER_DATA;
    s_ad[0].data_len = (uint8_t)sizeof s_mfr;
    s_ad[0].data     = s_mfr;
    /* Name for people with a phone scanner only (V2V-A); receivers match on the manufacturer data. 27 of 31 bytes. */
    s_ad[1].type     = BT_DATA_NAME_COMPLETE;
    s_ad[1].data_len = (uint8_t)(sizeof(V2V_BLE_NAME_RW612_A) - 1u);
    s_ad[1].data     = (const uint8_t *)V2V_BLE_NAME_RW612_A;

    int err;
    if (s_advertising)
    {
        err = bt_le_adv_update_data(s_ad, 2, NULL, 0);
    }
    else
    {
        err = bt_le_adv_start(BT_LE_ADV_PARAM(BT_LE_ADV_OPT_USE_IDENTITY, ADV_MIN_UNITS, ADV_MAX_UNITS, NULL), s_ad, 2,
                              NULL, 0);
        s_advertising = (err == 0);
    }
    if (err != 0)
    {
        s_st.adv_err++;
        board_log("ble: adv error %d", err);
    }
}

static void adv_stop(void)
{
    if (s_advertising)
    {
        int err = bt_le_adv_stop();
        if (err != 0)
        {
            s_st.adv_err++;
            board_log("ble: adv stop error %d", err);
        }
        s_advertising = false;
    }
}

static void handle_rx(const ble_ev_t *ev)
{
    alert_cmd_t cmd;
    v2v_adv_status_t st = v2v_adv_to_cmd(&ev->pkt, s_node_id, &cmd);
    if (st == V2V_ADV_ERR_SELF)
    {
        s_st.self++;
        return;
    }
    if (st != V2V_ADV_OK)
    {
        s_st.unknown++;
        return;
    }
    if (alert_cmd_dedupe_seen(&s_dedupe, &cmd))
    {
        s_st.dup++;
        return;
    }
    if (xQueueSend(s_rxq, &cmd, 0) != pdTRUE)
    {
        s_st.rx_drop++;
        return;
    }
    s_st.rx++;
    if (cmd.kind == ALERT_CMD_ALERT)
    {
        board_log("ble: rx alert %s/%s %u ms from=%s seq=%u rssi=%d (BLE, no broker)", type_name(ev->pkt.alert_type),
                  sev_name(ev->pkt.severity), (unsigned)cmd.duration_ms, cmd.source_node, (unsigned)ev->pkt.seq,
                  (int)ev->rssi);
    }
    else
    {
        board_log("ble: rx clear %s from=%s seq=%u rssi=%d (BLE, no broker)", type_name(ev->pkt.alert_type),
                  cmd.source_node, (unsigned)ev->pkt.seq, (int)ev->rssi);
    }
}

static void handle_tx(const ble_ev_t *ev)
{
    v2v_packet_t pkt;
    if (!v2v_adv_tx_make(&s_tx, (v2v_alert_type_t)ev->type, (v2v_severity_t)ev->sev, ev->clear != 0u, ev->ts_ms, &pkt))
    {
        s_st.tx_drop++;
        return;
    }
    adv_set(&pkt);
    board_log("ble: tx %s %s/%s seq=%u", (ev->clear != 0u) ? "clear" : "alert", type_name(ev->type), sev_name(ev->sev),
              (unsigned)pkt.seq);
}

static bool stack_up(void)
{
    /* Wi-Fi first (SDK coex order), but never wait for it forever: BLE must work without Wi-Fi. */
    TickType_t t0 = xTaskGetTickCount();
    while (!s_wifi_started && ((xTaskGetTickCount() - t0) < pdMS_TO_TICKS(APP_BLE_WIFI_WAIT_MS)))
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    board_log("ble: starting (wifi_started=%d after %u ms) heap=%u", (int)s_wifi_started,
              (unsigned)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS), (unsigned)xPortGetFreeHeapSize());
    vTaskDelay(pdMS_TO_TICKS(APP_BLE_AFTER_WIFI_MS));

    psa_status_t ps = psa_crypto_init(); /* idempotent; EdgeFast host crypto (gSecLibUsePsa_d) needs it */
    if (ps != PSA_SUCCESS)
    {
        board_log("ble: psa_crypto_init failed %d", (int)ps);
    }
    int err = bt_enable(NULL); /* NULL: synchronous */
    if (err != 0)
    {
        board_log("ble: bt_enable failed %d, node keeps running without BLE", err);
        return false;
    }
    board_log("ble: bt_enable ok heap=%u heap_min=%u", (unsigned)xPortGetFreeHeapSize(),
              (unsigned)xPortGetMinimumEverFreeHeapSize());
#if (defined(CONFIG_BT_SETTINGS) && (CONFIG_BT_SETTINGS > 0))
    /* With CONFIG_BT_SETTINGS the host is not "ready" (scan/adv return -EAGAIN) until settings_load() runs:
     * NXP does the same right after bt_enable (edgefast shell_bt.c, bt_ready()). First boot formats littlefs. */
    err = settings_load();
    board_log("ble: settings_load %d", err);
#endif

    uint16_t seed = 0u;
    if (bt_rand(&seed, sizeof seed) != 0)
    {
        seed = (uint16_t)(xTaskGetTickCount() * 2654435761u >> 16); /* fallback: boot timing */
    }
    v2v_adv_tx_init(&s_tx, s_node_id, seed); /* random start: ble-adv.md, "seq start" */

    struct bt_le_scan_param sp = BT_LE_SCAN_PARAM_INIT(BT_LE_SCAN_TYPE_PASSIVE, BT_LE_SCAN_OPT_NONE, SCAN_INT_UNITS,
                                                       SCAN_WIN_UNITS);
    err = bt_le_scan_start(&sp, scan_cb);
    for (unsigned tries = 0u; (err == -EAGAIN) && (tries < 20u); tries++) /* host not ready yet: up to ~2 s */
    {
        vTaskDelay(pdMS_TO_TICKS(100u));
        err = bt_le_scan_start(&sp, scan_cb);
    }
    if (err != 0)
    {
        board_log("ble: scan start failed %d, node keeps running without BLE", err);
        return false;
    }
    board_log("ble: ready scan=%u/%u ms adv=%u-%u ms burst=%u ms seq0=%u heap=%u heap_min=%u",
              (unsigned)APP_BLE_SCAN_WINDOW_MS, (unsigned)APP_BLE_SCAN_INTERVAL_MS, (unsigned)V2V_BLE_ADV_INTERVAL_MIN_MS,
              (unsigned)V2V_BLE_ADV_INTERVAL_MAX_MS, (unsigned)V2V_BLE_BURST_MS, (unsigned)seed,
              (unsigned)xPortGetFreeHeapSize(), (unsigned)xPortGetMinimumEverFreeHeapSize());
    return true;
}

static void v2v_ble_task(void *arg)
{
    (void)arg;
    if (!stack_up())
    {
        vTaskDelete(NULL);
        return;
    }
    s_ready = true;

    TickType_t burst_end = 0;
    for (;;)
    {
        TickType_t wait = portMAX_DELAY;
        if (s_advertising)
        {
            TickType_t now = xTaskGetTickCount();
            wait           = ((TickType_t)(burst_end - now) <= pdMS_TO_TICKS(V2V_BLE_BURST_MS)) ? (burst_end - now) : 0;
        }
        ble_ev_t ev;
        if (xQueueReceive(s_evq, &ev, wait) != pdTRUE)
        {
            adv_stop(); /* burst over, nothing newer: silent until the next local event */
            continue;
        }
        if (ev.kind == EV_RX)
        {
            handle_rx(&ev);
        }
        else
        {
            handle_tx(&ev);
            burst_end = xTaskGetTickCount() + pdMS_TO_TICKS(V2V_BLE_BURST_MS); /* a newer event restarts the burst */
        }
        if (s_advertising && ((TickType_t)(xTaskGetTickCount() - burst_end) < (TickType_t)0x80000000u))
        {
            adv_stop(); /* burst time elapsed while handling RX events */
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */
bool v2v_ble_start(uint16_t node_id)
{
    s_node_id = node_id;
    alert_cmd_dedupe_init(&s_dedupe);
    s_evq = xQueueCreate(EVQ_LEN, sizeof(ble_ev_t));
    s_rxq = xQueueCreate(RXQ_LEN, sizeof(alert_cmd_t));
    if ((s_evq == NULL) || (s_rxq == NULL) ||
        (xTaskCreate(v2v_ble_task, "v2v_ble", APP_BLE_STACK_WORDS, NULL, APP_BLE_PRIO, NULL) != pdPASS))
    {
        board_log("ble: FATAL queue/task creation failed, node keeps running without BLE");
        return false;
    }
    return true;
}

void v2v_ble_wifi_started(void)
{
    s_wifi_started = true;
}

void v2v_ble_tx(v2v_alert_type_t type, v2v_severity_t severity, bool clear, uint32_t ts_ms)
{
    if (!s_ready || (s_evq == NULL))
    {
        s_st.tx_drop++;
        return;
    }
    ble_ev_t ev;
    (void)memset(&ev, 0, sizeof ev);
    ev.kind  = EV_TX;
    ev.type  = (uint8_t)type;
    ev.sev   = (uint8_t)severity;
    ev.clear = clear ? 1u : 0u;
    ev.ts_ms = ts_ms;
    if (xQueueSend(s_evq, &ev, 0) != pdTRUE)
    {
        s_st.tx_drop++;
        return;
    }
    s_st.tx++;
}

bool v2v_ble_poll(alert_cmd_t *out)
{
    return (s_rxq != NULL) && (out != NULL) && (xQueueReceive(s_rxq, out, 0) == pdTRUE);
}

bool v2v_ble_ready(void)
{
    return s_ready;
}

void v2v_ble_stats(v2v_ble_stats_t *out)
{
    if (out != NULL)
    {
        *out = *(const v2v_ble_stats_t *)&s_st;
    }
}
