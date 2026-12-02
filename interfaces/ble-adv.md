# BLE advertising — V2V transport

Contract **v0.3** (2026-12-02): adds the Complete Local Name element (packet unchanged, `version` byte stays
`0x02`). v0.2 (2026-12-01) replaced the GATT design of v0.1 (superseded by
[ADR-0006](../docs/adr/0006-ble-advertising-broadcast-for-v2v.md); the old UUIDs, the Alert / NodeInfo
characteristics and the central/peripheral roles are gone).

Binary layouts are defined in C by [`c/v2v_protocol.h`](c/v2v_protocol.h). If they ever disagree,
**the header wins** and this document gets fixed. Pure encode/decode logic: `firmware/common/v2v_adv`.

Every number marked "(target, to validate)" is unmeasured (golden rule 5).

## Model

Each node **broadcasts** its alert events and **scans** for the other nodes' broadcasts. No connection, no
pairing, no roles, no acknowledgement. Both nodes run the same symmetric logic and scale to more than two
vehicles. The MQTT path is independent: a BLE alert never needs Wi-Fi or the broker.

## Advertising PDU

- Legacy advertising, PDU type `ADV_NONCONN_IND` (non-connectable, non-scannable, no scan response), 1M PHY,
  all three advertising channels. No extended advertising.
- The advertising data is **two** AD elements, in this order (a Flags element is optional and omitted):

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 1 | AD length | `19` (type + company ID + packet) |
| 1 | 1 | AD type | `0xFF` Manufacturer Specific Data (`V2V_BLE_AD_TYPE_MFR`) |
| 2 | 2 | Company ID, little-endian | `0xFFFF` (`V2V_BLE_COMPANY_ID`) |
| 4 | 16 | `v2v_packet_t`, little-endian | layout below |
| 20 | 1 | AD length | `1 + name length` (`6` for a 5-character name) |
| 21 | 1 | AD type | `0x09` Complete Local Name (`V2V_BLE_AD_TYPE_NAME`) |
| 22 | n | Name, ASCII, no terminator | `V2V-A` (node `0x0001`) or `V2V-B` (node `0x0002`), at most `V2V_BLE_NAME_MAX_LEN` = 6 |

**Byte budget** (legacy advertising data, 31 bytes, `V2V_BLE_LEGACY_ADV_MAX`):

| Element | Bytes |
|---|---|
| Manufacturer Specific Data (2 + company 2 + packet 16) | 20 |
| Complete Local Name `V2V-A` / `V2V-B` (2 + 5) | 7 |
| **Sent today** | **27** |
| Flags, if ever added (2 + 1) | 3 |
| **Worst case with Flags** | **30 of 31** |

A 6-character name is the longest that still fits with Flags (3 + 20 + 2 + 6 = 31).

- **The name is for people only** (identifying the node in nRF Connect during the demo). Receivers find the
  Manufacturer Specific Data element **anywhere** in the payload and match on company ID + packet content; they
  **never** match, filter or trust the name (it is unauthenticated text like the rest).

**Company ID `0xFFFF` is an ASSUMPTION.** Secondary sources (Nordic Semiconductor support threads) say it is a
value for testing and internal use before a company ID is assigned, not for shipping products. Supporting
observation (2026-12-02, bench): nRF Connect for iOS labels our `0xFFFF` manufacturer data as *"Bluetooth SIG
Specification Reserved Default Vendor ID for Remote Devices Without Device ID Service Record"*, i.e. the app's own
company table treats it as a reserved default, not as a vendor's ID. This is still not the primary source: the official
Bluetooth SIG Assigned Numbers / Core Specification Supplement was not consulted. Approved by the team for the class
demo (2026-12-01). It is a single `#define`.

**Bench capture of a real packet** (node B, BOOT = manual alert, nRF Connect 2026-12-02 16:42:03, RSSI -36 dBm,
"Connectable: No", events ~66-70 ms apart): manufacturer data `<FFFF> 02 01 00 01 02 00 55 93 08 1F 13 00 A3 79 00 00`
= version 0x02, `manual`, `info`, flags CRC, node `0x0002`, seq 37717, ts 1,253,128 ms, CRC `0x79A3` (recomputed: match).

## Packet — `v2v_packet_t` (16 bytes, little-endian)

| Offset | Size | Field | Notes |
|---|---|---|---|
| 0 | 1 | `version` | `V2V_PROTOCOL_VERSION` (`0x02` = v0.2). Receivers drop a packet whose **major** (high nibble) differs; a different minor is accepted. |
| 1 | 1 | `alert_type` | `v2v_alert_type_t`, `1..4`. `0` (`NONE`) is never transmitted. |
| 2 | 1 | `severity` | `v2v_severity_t`, `0..2` |
| 3 | 1 | `flags` | bit0 `V2V_FLAG_CRC_PRESENT`, bit1 `V2V_FLAG_CLEAR`; unknown bits are ignored on receive |
| 4 | 2 | `node_id` | sender id (table in [`README.md`](README.md)) |
| 6 | 2 | `seq` | per-sender counter, wraps at 65535 |
| 8 | 4 | `timestamp_ms` | sender uptime in ms (informative; not used for ordering) |
| 12 | 2 | `crc16` | CRC-16/CCITT-FALSE (poly `0x1021`, init `0xFFFF`) over bytes 0..11; valid only if `V2V_FLAG_CRC_PRESENT` |
| 14 | 2 | `reserved` | `0` on send; ignored on receive |

`V2V_FLAG_CLEAR`: this packet **ends** the alert named in `alert_type` (which must not be `NONE`). `severity`
is that of the alert that ended. Both nodes send the CRC (`V2V_FLAG_CRC_PRESENT` set).

Example — `hard_brake`, `critical`, node `0x0001`, seq 17, ts 123789 ms, no CRC, full AD element:

```
13 FF FF FF | 02 02 02 00 | 01 00 | 11 00 | 8D E3 01 00 | 00 00 | 00 00
len typ  company  ver typ sev flg  node    seq    timestamp     crc16   rsvd
```

Why an optional application CRC if BLE already has one: the link-layer CRC only protects the air interface;
this one protects the application path (buffer copies, a future relay over another transport). It is not
authentication.

## Transmit rules

- **Trigger:** a *local* alert starts (`alert_type != NONE`) or ends (`V2V_FLAG_CLEAR`). A received alert
  (BLE or MQTT `cmd`) **never** causes a transmission (no loops, same rule as DEC-013).
- **Burst:** advertise at 30–60 ms interval (`V2V_BLE_ADV_INTERVAL_MIN_MS/MAX_MS`, target, to validate) for
  `V2V_BLE_BURST_MS` = 1000 ms (target, to validate), then stop. The burst repeats the **same**
  `(node_id, seq)`. One `seq` per alert start and one per clear.
- **New event during a burst:** update the payload, new `seq`, restart the burst timer.
- **Between bursts the node is silent** (no continuous advertising), so the radio time goes to Wi-Fi.
- **`seq` start:** a random 16-bit value at boot, so a node that reboots is not dropped by the other node's
  de-duplication table as "already seen".

## Receive rules

- **Scan:** passive, continuous in the background; interval 100 ms, window 50 ms
  (`V2V_BLE_SCAN_INTERVAL_MS`, `V2V_BLE_SCAN_WINDOW_MS`; target, to validate). **Controller / library
  duplicate filtering must be OFF** (a repeated packet from the same address is a new alert, or a burst
  repeat that the application de-duplicates itself).
- **Drop** (and count) when: no Manufacturer Specific Data element, company ID differs, element is not
  18 bytes, `version` major differs, `alert_type` not in `1..4`, `severity` > 2, `V2V_FLAG_CRC_PRESENT` set
  and the CRC does not match, `node_id` unknown or equal to the node's own id.
- **De-duplicate** by `(node_id, seq)`, 16 slots (`alert_cmd_dedupe_t`). Origin string = `ble-` + the MQTT
  node name (`ble-rw612-a`, `ble-esp32-b`), which keeps BLE (uint16 `seq`) and MQTT (uint32 `seq`) apart.
- **Apply** through the same path as an MQTT `cmd`: an alert runs for `V2V_BLE_RX_ALERT_MS` = 3000 ms (the
  packet carries no duration; DEC-013 default) and is merged with the local alert as in DEC-013 (the more
  severe wins); a clear packet ends the remote alert.
- **Show it:** log and LCD text say the alert arrived by BLE; telemetry carries the counters `ble_rx`,
  `ble_tx` (see `mqtt-topics.md`).

## Identifiers

BLE `node_id` ↔ MQTT `node_id`: see [`README.md`](README.md) (`rw612-a` = `0x0001`, `esp32-b` = `0x0002`).

## NodeInfo

`v2v_node_info_t` and `V2V_CAP_*` stay in the header, unused, until a decision to remove them. They are not
transmitted (the GATT NodeInfo characteristic no longer exists).

## To validate

- [ ] End-to-end latency (REQ-NF-001) and miss rate per burst, with Wi-Fi/MQTT running.
- [ ] Burst length, advertising interval, scan interval/window (all marked target, to validate above).
- [ ] Minimum legal non-connectable advertising interval on both controllers.
- [ ] Security: advertisements are unauthenticated and spoofable. Out of scope for the class demo; decide
      before any public use.
