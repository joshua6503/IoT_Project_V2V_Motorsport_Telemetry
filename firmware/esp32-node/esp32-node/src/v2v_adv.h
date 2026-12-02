/* AUTO-GENERATED COPY — edit interfaces/c/ instead.
 * Source: firmware/common/include/v2v_adv.h
 * Regenerate with: python tools/sync_protocol.py
 */
/**
 * @file v2v_adv.h
 * @brief Pure logic for V2V over BLE advertising (interfaces/ble-adv.md, ADR-0006): wire (de)serialisation of
 *        v2v_packet_t, CRC-16, the Manufacturer Specific Data element, receive validation, and the mapping
 *        of a received packet to an alert_cmd_t (the same path a dashboard command takes, DEC-013).
 *
 * Hardware-independent: no SDK, no RTOS, no BLE stack, no I/O, no allocation. The BLE host (EdgeFast on the
 * RW612, Arduino BLE on the ESP32) only moves bytes in and out of these functions.
 *
 * Wire byte order is little-endian; every field is (de)serialised one by one, never by memcpy of the struct.
 */
#ifndef V2V_ADV_H
#define V2V_ADV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "alert_cmd.h"
#include "v2v_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    V2V_ADV_OK = 0,
    V2V_ADV_ERR_ARG,     /**< NULL pointer or buffer too small. */
    V2V_ADV_ERR_NO_MFR,  /**< No Manufacturer Specific Data element in the advertising data. */
    V2V_ADV_ERR_COMPANY, /**< Manufacturer data present, but not our company ID. */
    V2V_ADV_ERR_LENGTH,  /**< Element or payload length wrong, or the AD structure is truncated. */
    V2V_ADV_ERR_VERSION, /**< Protocol major version differs. */
    V2V_ADV_ERR_FIELD,   /**< alert_type not 1..4 or severity > 2. */
    V2V_ADV_ERR_CRC,     /**< V2V_FLAG_CRC_PRESENT set and the CRC does not match. */
    V2V_ADV_ERR_NODE,    /**< node_id is not a known node. */
    V2V_ADV_ERR_SELF     /**< node_id is this node's own id. */
} v2v_adv_status_t;

/** Short name of a status for logs ("OK", "ERR_CRC", ...). */
const char *v2v_adv_status_name(v2v_adv_status_t s);

/** CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, no final xor). */
uint16_t v2v_crc16(const uint8_t *data, size_t len);

/** Serialise @p pkt to 16 little-endian bytes. @p out must hold V2V_PACKET_SIZE bytes. Written as is (no CRC update). */
void v2v_packet_write(const v2v_packet_t *pkt, uint8_t *out);

/** Parse 16 little-endian bytes. No validation. */
void v2v_packet_read(const uint8_t *in, v2v_packet_t *pkt);

/**
 * @brief Build the whole advertising element (length byte, type 0xFF, company ID, packet): V2V_BLE_AD_LEN bytes.
 *        If V2V_FLAG_CRC_PRESENT is set in @p pkt->flags the CRC is computed here; `reserved` is sent as 0.
 * @return V2V_BLE_AD_LEN, or 0 if @p cap is too small or an argument is NULL.
 */
size_t v2v_adv_encode(const v2v_packet_t *pkt, uint8_t *out, size_t cap);

/**
 * @brief Validate Manufacturer Specific Data bytes (company ID + packet, V2V_BLE_MFR_LEN bytes, without the
 *        length and type bytes; this is what Arduino's getManufacturerData() returns).
 *        Checks, in this order: length, company ID, version major, alert_type and severity range, CRC (if flagged).
 */
v2v_adv_status_t v2v_adv_decode_mfr(const uint8_t *mfr, size_t len, v2v_packet_t *out);

/**
 * @brief Find and validate the V2V element in a received advertising payload (a sequence of AD structures,
 *        as in a bt_le_scan_cb_t callback). Other AD elements are skipped. The first Manufacturer Specific Data
 *        element with our company ID is decoded.
 */
v2v_adv_status_t v2v_adv_find(const uint8_t *ad, size_t len, v2v_packet_t *out);

/** MQTT node name of a BLE node_id ("rw612-a", "esp32-b") or NULL if unknown (interfaces/README.md). */
const char *v2v_adv_node_name(uint16_t node_id);

/** De-duplication origin of a BLE node_id ("ble-rw612-a", "ble-esp32-b") or NULL if unknown. */
const char *v2v_adv_origin(uint16_t node_id);

/**
 * @brief Turn a validated packet into the command the DEC-013 path already handles: an alert (duration
 *        V2V_BLE_RX_ALERT_MS) or, with V2V_FLAG_CLEAR, a clear. origin = "ble-<node>", seq = pkt->seq,
 *        source_node = "<node>". Feed the result to alert_cmd_dedupe_seen() and then to the remote-alert code.
 * @param self_node_id this node's own BLE id; a packet carrying it is rejected (V2V_ADV_ERR_SELF).
 * @return V2V_ADV_OK, V2V_ADV_ERR_NODE, V2V_ADV_ERR_SELF, V2V_ADV_ERR_ARG.
 */
v2v_adv_status_t v2v_adv_to_cmd(const v2v_packet_t *pkt, uint16_t self_node_id, alert_cmd_t *out);

/** Transmit-side state: this node's id and the next sequence number. */
typedef struct
{
    uint16_t node_id;
    uint16_t seq;
} v2v_adv_tx_t;

/**
 * @brief @p seed is the first sequence number; pass a random value at every boot (a restart at 0 would be
 *        dropped by the other node's de-duplication table as already seen).
 */
void v2v_adv_tx_init(v2v_adv_tx_t *tx, uint16_t node_id, uint16_t seed);

/**
 * @brief Build the packet for a local alert start (@p clear false) or end (@p clear true) and advance seq.
 *        Version, node_id, seq, V2V_FLAG_CRC_PRESENT (and V2V_FLAG_CLEAR) are set; the CRC is filled by
 *        v2v_adv_encode().
 * @return false (and @p out zeroed, seq unchanged) if alert_type is not 1..4 or severity > 2.
 */
bool v2v_adv_tx_make(v2v_adv_tx_t *tx, v2v_alert_type_t type, v2v_severity_t severity, bool clear, uint32_t ts_ms,
                     v2v_packet_t *out);

#ifdef __cplusplus
}
#endif

#endif /* V2V_ADV_H */
