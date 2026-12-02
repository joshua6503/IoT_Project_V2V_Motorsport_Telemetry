/**
 * node_ble.cpp - see node_ble.h.
 */
#include "node_ble.h"

#if BLE_ENABLE

#include <Arduino.h>
#include <BLEAdvertising.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <esp_bt.h>
#include <esp_random.h>

#include "src/v2v_adv.h"

#ifndef NODE_ID_NUM
#error "config.h must define NODE_ID_NUM (BLE node id, interfaces/README.md)"
#endif

/* Radio parameters from the contract (all target, to validate). Advertising interval unit: 0.625 ms. */
#ifndef BLE_ADV_MIN_UNITS
#define BLE_ADV_MIN_UNITS ((V2V_BLE_ADV_INTERVAL_MIN_MS * 8u) / 5u)
#endif
#ifndef BLE_ADV_MAX_UNITS
#define BLE_ADV_MAX_UNITS ((V2V_BLE_ADV_INTERVAL_MAX_MS * 8u) / 5u)
#endif
#ifndef BLE_SCAN_INTERVAL_MS
#define BLE_SCAN_INTERVAL_MS V2V_BLE_SCAN_INTERVAL_MS
#endif
#ifndef BLE_SCAN_WINDOW_MS
#define BLE_SCAN_WINDOW_MS V2V_BLE_SCAN_WINDOW_MS
#endif
#ifndef BLE_BURST_MS
#define BLE_BURST_MS V2V_BLE_BURST_MS
#endif
/* Local name in the advertising data (interfaces/README.md mapping; people only, never matched on receive). */
#ifndef BLE_LOCAL_NAME
#if NODE_ID_NUM == 0x0002u
#define BLE_LOCAL_NAME V2V_BLE_NAME_ESP32_B
#else
#define BLE_LOCAL_NAME V2V_BLE_NAME_RW612_A
#endif
#endif
static_assert(sizeof(BLE_LOCAL_NAME) - 1u <= V2V_BLE_NAME_MAX_LEN, "BLE local name over the 31-byte budget");

#ifndef BLE_TASK_STACK
#define BLE_TASK_STACK 4096u
#endif

#define TX_QUEUE_LEN 4u
#define RX_QUEUE_LEN 8u

typedef struct
{
    v2v_packet_t pkt;
    int8_t       rssi;
} rx_item_t;

static QueueHandle_t s_txq;
static QueueHandle_t s_rxq;
static volatile bool s_ready = false;

static v2v_adv_tx_t        s_tx;      /* used by loop() only */
static alert_cmd_dedupe_t  s_dedupe;  /* used by loop() only (ble_poll) */
static ble_stats_t         s_st;      /* tx/tx_drop/rx/dup: loop(); bad/self/unknown/rx_drop: written by the BLE callback */

/* ------------------------------------------------------------------------- */
/* Receive: runs in the Bluedroid GAP callback, so it only validates and queues. */
/* ------------------------------------------------------------------------- */
class V2vScanCb : public BLEAdvertisedDeviceCallbacks
{
    void onResult(BLEAdvertisedDevice dev) override
    {
        v2v_packet_t pkt;
        v2v_adv_status_t st = v2v_adv_find(dev.getPayload(), dev.getPayloadLength(), &pkt);
        if ((st == V2V_ADV_ERR_NO_MFR) || (st == V2V_ADV_ERR_COMPANY))
        {
            return; /* somebody else's advertisement: the normal case, not counted */
        }
        if (st != V2V_ADV_OK)
        {
            s_st.bad++;
            return;
        }
        alert_cmd_t probe;
        st = v2v_adv_to_cmd(&pkt, (uint16_t)NODE_ID_NUM, &probe);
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
        rx_item_t it = {pkt, (int8_t)dev.getRSSI()};
        if (xQueueSend(s_rxq, &it, 0) != pdTRUE)
        {
            s_st.rx_drop++;
        }
    }
};
static V2vScanCb s_scan_cb;

/* ------------------------------------------------------------------------- */
/* BLE task: stack start, scan, advertising bursts                           */
/* ------------------------------------------------------------------------- */
static void send_burst(BLEAdvertising *adv, const v2v_packet_t *pkt)
{
    /* Manufacturer element first, then the Complete Local Name (ble-adv.md v0.3): 20 + 2 + 5 = 27 of 31 bytes.
     * The name is only for people with a phone scanner; receivers match on the manufacturer data. */
    static const char name[] = BLE_LOCAL_NAME;
    uint8_t ad[V2V_BLE_AD_LEN + 2u + sizeof(name) - 1u];
    if (v2v_adv_encode(pkt, ad, V2V_BLE_AD_LEN) != V2V_BLE_AD_LEN)
    {
        return;
    }
    ad[V2V_BLE_AD_LEN]      = (uint8_t)(sizeof(name) - 1u + 1u);
    ad[V2V_BLE_AD_LEN + 1u] = (uint8_t)V2V_BLE_AD_TYPE_NAME;
    memcpy(&ad[V2V_BLE_AD_LEN + 2u], name, sizeof(name) - 1u);
    BLEAdvertisementData data;
    data.addData((char *)ad, sizeof ad);
    /* In core 3.3.8 setAdvertisementData() configures the raw data and the GAP handler starts advertising when
     * the controller confirms it (BLEAdvertising.cpp, ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT), using the
     * parameters set in ble_task(). Stop first so a second burst restarts cleanly. To validate on the bench. */
    adv->stop();
    adv->setAdvertisementData(data);
}

static void ble_task(void *arg)
{
    (void)arg;
    /* BLE-only controller. BLEDevice::init() calls btStart(), which in core 3.3.8 starts the controller in BTDM
     * mode (esp32-hal-bt.c:32-33, sdkconfig BTDM) and keeps the classic-BT controller memory. With Wi-Fi + MQTT +
     * LCD that left ~24 KB of heap and a bench run aborted in BLEScan::handleGAPEvent (operator new, bad_alloc,
     * BLEScan.cpp:380, 2026-12-02). Releasing classic BT before the controller init returns that memory to the
     * heap; btStartMode(BT_MODE_BLE) then starts BLE only and BLEDevice::init() finds the controller enabled. */
    uint32_t heap_before = ESP.getFreeHeap();
    esp_err_t rel        = esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
    bool started         = btStartMode(BT_MODE_BLE);
    Serial.printf("[ble] controller BLE-only: release=%d start=%d heap %lu -> %lu\n", (int)rel, (int)started,
                  (unsigned long)heap_before, (unsigned long)ESP.getFreeHeap());
    BLEDevice::init(""); /* no name: it would not fit next to the 20-byte element and is not needed */
    BLEAdvertising *adv = BLEDevice::getAdvertising();
    adv->setScanResponse(false);
    adv->setAdvertisementType(ADV_TYPE_NONCONN_IND); /* non-connectable, non-scannable (ble-adv.md) */
    adv->setMinInterval(BLE_ADV_MIN_UNITS);
    adv->setMaxInterval(BLE_ADV_MAX_UNITS);

    BLEScan *scan = BLEDevice::getScan();
    scan->setAdvertisedDeviceCallbacks(&s_scan_cb, true /* wantDuplicates: a burst repeats the same packet */, false);
    scan->setActiveScan(false); /* passive */
    scan->setInterval(BLE_SCAN_INTERVAL_MS);
    scan->setWindow(BLE_SCAN_WINDOW_MS);
    bool scanning = scan->start(0, nullptr, false); /* 0 = until stopped */
    Serial.printf("[ble] ready scan=%d adv=%u-%u units burst=%lu ms heap=%lu min=%lu\n", (int)scanning,
                  (unsigned)BLE_ADV_MIN_UNITS, (unsigned)BLE_ADV_MAX_UNITS, (unsigned long)BLE_BURST_MS,
                  (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap());
    s_ready = scanning;

    for (;;)
    {
        v2v_packet_t pkt;
        if (xQueueReceive(s_txq, &pkt, portMAX_DELAY) != pdTRUE)
        {
            continue;
        }
        /* A burst: keep advertising for BLE_BURST_MS; a newer packet replaces the data and restarts the timer. */
        for (;;)
        {
            send_burst(adv, &pkt);
            if (xQueueReceive(s_txq, &pkt, pdMS_TO_TICKS(BLE_BURST_MS)) != pdTRUE)
            {
                break; /* timer elapsed with nothing newer */
            }
        }
        adv->stop();
    }
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */
void ble_start(void)
{
    s_txq = xQueueCreate(TX_QUEUE_LEN, sizeof(v2v_packet_t));
    s_rxq = xQueueCreate(RX_QUEUE_LEN, sizeof(rx_item_t));
    alert_cmd_dedupe_init(&s_dedupe);
    v2v_adv_tx_init(&s_tx, (uint16_t)NODE_ID_NUM, (uint16_t)(esp_random() & 0xFFFFu)); /* random start: ble-adv.md */
    if ((s_txq == NULL) || (s_rxq == NULL) ||
        (xTaskCreate(ble_task, "ble", BLE_TASK_STACK, NULL, 1, NULL) != pdPASS))
    {
        Serial.println("[ble] FATAL: queue/task creation failed, node keeps running without BLE");
    }
}

void ble_tx(v2v_alert_type_t type, v2v_severity_t severity, bool clear, uint32_t now_ms)
{
    v2v_packet_t pkt;
    if ((s_txq == NULL) || !v2v_adv_tx_make(&s_tx, type, severity, clear, now_ms, &pkt))
    {
        s_st.tx_drop++;
        return;
    }
    if (xQueueSend(s_txq, &pkt, 0) != pdTRUE)
    {
        s_st.tx_drop++;
        return;
    }
    s_st.tx++;
    Serial.printf("[ble] tx %s type=%u sev=%u seq=%u\n", clear ? "clear" : "alert", (unsigned)pkt.alert_type,
                  (unsigned)pkt.severity, (unsigned)pkt.seq);
}

bool ble_poll(ble_event_t *out)
{
    rx_item_t it;
    while ((s_rxq != NULL) && (xQueueReceive(s_rxq, &it, 0) == pdTRUE))
    {
        alert_cmd_t cmd;
        if (v2v_adv_to_cmd(&it.pkt, (uint16_t)NODE_ID_NUM, &cmd) != V2V_ADV_OK)
        {
            continue; /* already screened in the callback; defensive */
        }
        if (alert_cmd_dedupe_seen(&s_dedupe, &cmd))
        {
            s_st.dup++;
            continue;
        }
        s_st.rx++;
        if (out != NULL)
        {
            out->cmd     = cmd;
            out->rssi    = it.rssi;
            out->node_id = it.pkt.node_id;
        }
        return true;
    }
    return false;
}

bool ble_ready(void)
{
    return s_ready;
}

void ble_stats(ble_stats_t *out)
{
    if (out != NULL)
    {
        *out = s_st;
    }
}

#endif /* BLE_ENABLE */
