/**
 * node_ble.h - V2V over BLE advertising for node B (interfaces/ble-adv.md, ADR-0006).
 *
 * Library: the built-in Arduino "BLE" library of core 3.3.8 (Bluedroid), decision of 2026-12-01
 * (docs/ble-v2v-plan.md section 9). NimBLE-Arduino only if this fails on size, RAM or coexistence.
 *
 * Broadcaster + observer only: no GATT server, no connection. Packet encode/decode, validation and the
 * mapping to a command are the shared pure logic in src/v2v_adv.* (generated copy of firmware/common).
 *
 *   ble_tx()   non-blocking: queues one packet; the BLE task advertises it for V2V_BLE_BURST_MS, then stops.
 *   ble_poll() non-blocking: returns the next NEW alert / clear heard from another node (validated and
 *              de-duplicated by (node, seq)). Call from loop() and apply it like an MQTT cmd.
 *
 * A received alert never causes a transmission (no loops). Behind BLE_ENABLE: with 0 nothing here is compiled,
 * the BLE library is not linked and the image does not grow. BLE_ENABLE 1 needs the huge_app partition on a
 * 4 MB board (the built-in BLE adds about 726 KB of flash, measured 2026-12-01).
 */
#ifndef NODE_BLE_H
#define NODE_BLE_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "src/alert_cmd.h"
#include "src/v2v_protocol.h"

#ifndef BLE_ENABLE
#define BLE_ENABLE 0
#endif

/** One new alert or clear heard from another node. cmd.kind/alert_type/severity/duration_ms/seq/origin/source_node
 *  are filled as for an MQTT cmd (DEC-013), so the loop() code that applies a cmd applies this too. */
typedef struct
{
    alert_cmd_t cmd;
    int8_t      rssi;
    uint16_t    node_id; /* BLE node id of the sender */
} ble_event_t;

/** Counters since boot (serial `[st]` line and telemetry ble_rx / ble_tx). */
typedef struct
{
    uint32_t tx;       /* bursts started */
    uint32_t tx_drop;  /* packets not sent: TX queue full or invalid alert */
    uint32_t rx;       /* new alerts / clears accepted (after de-duplication) */
    uint32_t dup;      /* valid V2V packets dropped as repeats of a burst */
    uint32_t bad;      /* V2V company ID but invalid (length, version, field, CRC) */
    uint32_t self;     /* own node id heard back */
    uint32_t unknown;  /* node id not in interfaces/README.md */
    uint32_t rx_drop;  /* RX queue full */
} ble_stats_t;

#if BLE_ENABLE

/** Create the BLE task (it starts the stack, the passive scan and serves ble_tx). Call once from setup(), after net_init(). */
void ble_start(void);

/** Queue a local alert start (clear=false) or end (clear=true) for broadcast. Never blocks. now_ms = millis(). */
void ble_tx(v2v_alert_type_t type, v2v_severity_t severity, bool clear, uint32_t now_ms);

/** Next new event from another node, or false. Never blocks. Call only from loop(). */
bool ble_poll(ble_event_t *out);

/** True once the stack is up and the scan is running. */
bool ble_ready(void);

void ble_stats(ble_stats_t *out);

#else

static inline void ble_start(void) {}
static inline void ble_tx(v2v_alert_type_t, v2v_severity_t, bool, uint32_t) {}
static inline bool ble_poll(ble_event_t *) { return false; }
static inline bool ble_ready(void) { return false; }
static inline void ble_stats(ble_stats_t *out)
{
    if (out != NULL)
    {
        *out = ble_stats_t{};
    }
}

#endif /* BLE_ENABLE */

#endif /* NODE_BLE_H */
