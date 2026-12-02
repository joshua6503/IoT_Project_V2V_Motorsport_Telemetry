# ADR-0006: V2V over BLE advertising broadcast, no GATT connection

- **Status:** Accepted (2026-12-01). Supersedes the connection/GATT part of [ADR-0001](0001-ble-for-v2v-instead-of-thread.md).
- **Date:** 2026-12-01
- **Deciders:** J. A. Chávez Montero (approved 2026-12-01), M. A. Mireles González, K. Rincones Partida, J. Santana Renteria

## Context

- [ADR-0001](0001-ble-for-v2v-instead-of-thread.md) chose BLE for V2V with a custom GATT
  service (RW612 as peripheral/server, ESP32 as central/client, see
  [`interfaces/ble-adv.md`](../../interfaces/ble-adv.md), formerly `ble-gatt.md`). Its own consequences already
  noted that point-to-point connections do not scale and that an advertising-based
  variant would be needed.
- V2V events (hard brake, obstacle, over-temperature) are small (`v2v_packet_t`, 16 bytes)
  and infrequent, and are naturally one-to-many.
- The RW612 must keep Wi-Fi/MQTT running while it uses BLE. Decision D5 (2026-12-01)
  rejects any BLE-only fallback: Wi-Fi and BLE run at the same time, based on the SDK
  example `coex_wifi_edgefast`.
- Whether the 16-byte packet fits the advertising payload with the service UUID or
  manufacturer data, and the advertising/scan intervals, are *to validate*.

## Decision

Each node **advertises** its V2V events and **scans** for the other node's
advertisements. There is no GATT connection, no pairing and no central/peripheral role
split. The BLE choice of ADR-0001 stays; only its connection/GATT mechanism is replaced.

The receiver dedupes by `(node_id, seq)`, as the protocol already defines.

## Consequences

- + No connection management; one less failure mode while Wi-Fi is active.
- + Scales to more than two vehicles without changes (one-to-many).
- + Both nodes run the same symmetric logic.
- − No delivery acknowledgement; latency depends on the advertising and scan intervals
  (measure, REQ-NF-001; target, to validate).
- − Advertising payload is small; the packet layout may need to change.
- Follow-up: change the contract in `interfaces/` first (golden rule 1), then implement in firmware.
  Contract done 2026-12-01: `interfaces/ble-adv.md` v0.2 (legacy non-connectable advertising, manufacturer
  data, company ID `0xFFFF` as an ASSUMPTION), `v2v_protocol.h` v0.2. Plan: `docs/ble-v2v-plan.md`.

## Alternatives considered

| Alternative | Why not (now) |
|---|---|
| GATT connection (ADR-0001 original) | Point-to-point, needs connection handling, does not scale beyond 2 nodes. |
| BLE-only fallback without Wi-Fi (D5) | Rejected by Joshua 2026-12-01: Wi-Fi and BLE must coexist on the RW612. |
| Thread / 802.15.4 mesh | Roadmap (F6); see ADR-0001. |
