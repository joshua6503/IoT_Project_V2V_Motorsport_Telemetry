/**
 * @file v2v_ble.h
 * @brief V2V over BLE advertising for the RW612 node (F5, ADR-0006, interfaces/ble-adv.md).
 *
 * Each node broadcasts a short burst of non-connectable advertisements when a LOCAL alert starts or ends, and
 * scans passively for the other nodes' bursts. No connection, no GATT. Encoding, validation and the
 * v2v_packet_t <-> alert_cmd_t mapping are the pure functions of firmware/common/v2v_adv.
 *
 * BLE never depends on Wi-Fi or the broker: the "v2v_ble" task starts the stack after Wi-Fi reports
 * started (v2v_ble_wifi_started(), from the tlm task) or after a timeout, whichever comes first.
 *
 * Threading:
 *  - v2v_ble_tx() and v2v_ble_poll() are called from the sense task only; both are non-blocking.
 *  - The EdgeFast scan callback (BT RX task) only screens a packet and queues it.
 *  - The v2v_ble task owns the stack calls, the burst timer, de-duplication and the BLE log lines
 *    (the sense task never prints).
 *  - No board_time_* here (not reentrant, see main_mp2.c); timing uses the FreeRTOS tick.
 */
#ifndef V2V_BLE_H
#define V2V_BLE_H

#include <stdbool.h>
#include <stdint.h>

#include "alert_cmd.h"
#include "v2v_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Counters since boot (plain 32-bit values, read without a lock). */
typedef struct
{
    uint32_t tx;       /**< bursts requested and queued (alert + clear) */
    uint32_t tx_drop;  /**< TX requests dropped (stack not ready, queue full) */
    uint32_t rx;       /**< new (de-duplicated) packets applied */
    uint32_t dup;      /**< repeats of a packet already applied (burst repeats) */
    uint32_t bad;      /**< our company ID but invalid (length, version, field, CRC) */
    uint32_t self;     /**< our own node id heard back */
    uint32_t unknown;  /**< unknown node id */
    uint32_t rx_drop;  /**< valid packet lost because a queue was full */
    uint32_t adv_err;  /**< bt_le_adv_start / update / stop errors */
} v2v_ble_stats_t;

/** Create the queues and the v2v_ble task. Call once from main() before the scheduler starts. */
bool v2v_ble_start(uint16_t node_id);

/** Tell the BLE task that Wi-Fi has started (WPL_Start returned), so the controller can come up next to it. */
void v2v_ble_wifi_started(void);

/**
 * @brief Request a burst for a LOCAL alert start (@p clear false) or end (@p clear true). Non-blocking.
 * A received alert must never be passed here (no loops, ble-adv.md).
 */
void v2v_ble_tx(v2v_alert_type_t type, v2v_severity_t severity, bool clear, uint32_t ts_ms);

/** @brief Next de-duplicated remote alert/clear heard over BLE, ready for alert_actuation_remote(). Non-blocking. */
bool v2v_ble_poll(alert_cmd_t *out);

/** true once the stack is up and scanning. */
bool v2v_ble_ready(void);

void v2v_ble_stats(v2v_ble_stats_t *out);

#ifdef __cplusplus
}
#endif

#endif /* V2V_BLE_H */
