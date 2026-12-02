# V2V over BLE advertising: implementation plan (F5, ADR-0006)

- **Status:** APPROVED with the decisions of section 9 (2026-12-01). Steps 0 and 1 done; ESP32 and RW612 integration wait for the other sessions' commits (section 9).
- **Date:** 2026-12-01
- **Scope of this document:** investigation and plan only. No firmware, no `interfaces/` change was made.
- **Decisions this plan builds on:** ADR-0006 (advertising broadcast, no GATT), D3, D5 (Wi-Fi and BLE at the same
  time on the RW612, no BLE-only fallback), DEC-013 (cmd path, dedupe by `(origin, seq)`), golden rule 1 (contracts first).

Citation conventions. `SDK:` = path under `C:\Users\joshu\Desktop\IOT\rw612-tutor\sdk\` (SDK 26.06.00 copy used by the tutor).
`PRJ:` = path under `firmware/rw612-node/V2V_IOT/wifi_mqtt/` (our MCUXpresso project). `ARD:` = Arduino core 3.3.8 under
`%LOCALAPPDATA%\Arduino15\packages\esp32\`. `MEAS:` = measured today in this investigation (details in section 2.4).
Anything without a citation is marked ASSUMPTION or "to validate".

---

## 0. Summary

1. **The RW612 SRAM is not the constraint, the FreeRTOS heap array is.** Our image uses 0x5D5C0 B (373 KiB) of the 1216 KiB
   SRAM, and about 840 KiB are unused (PRJ: `Debug/V2V_IOT_wifi_mqtt.map`: `.bss` ends at 0x2005D5C0, `.stack` at 0x2012FC00;
   `Debug/V2V_IOT_wifi_mqtt_Debug_memory.ld`: SRAM length 0x130000). The heap is a fixed 60 KiB array
   (`.bss.ucHeap` 0xF000, `PRJ: source/FreeRTOSConfig.h:71`) whose minimum free was 7.6-8.1 KB with Wi-Fi + MQTT alone.
   BLE needs more than that; the fix is to raise `configTOTAL_HEAP_SIZE` (first try 160 KiB), not to squeeze tasks.
2. **The SDK example to follow is `coex_wifi_edgefast`.** Order: `wlan_init` -> `wlan_start` -> delay -> BLE controller
   (`PLATFORM_InitBle`) -> `bt_enable`. BLE host = EdgeFast (Zephyr-style API) over the Ethermind library.
3. **ESP32:** built-in Arduino `BLE` library (Bluedroid) adds **+726 KB flash** to the node B build and **overflows the default
   1.25 MB app partition** (MEAS). The partition scheme must change (`huge_app`); that is a flash-layout decision for Joshua.
4. **Contract first:** replace the GATT part of `interfaces/ble-gatt.md` with an advertising format; `v2v_packet_t` keeps its
   16 bytes (it fits a legacy advertising PDU) and gets one new flag bit for "clear".
5. Eight small steps, five of them need a board (section 7).

---

## 1. RW612 (node A)

### 1.1 What `coex_wifi_edgefast` initializes, and in which order

| # | What | Where |
|---|---|---|
| 1 | `BOARD_InitHardware()`, then `APP_InitServices()` (low power / sensors only if enabled) | `SDK: boards/frdmrw612/coex_examples/coex_wifi_edgefast/main.c:168-173`, `app_services_init.c:225-236` |
| 2 | One FreeRTOS task `main` (prio `configMAX_PRIORITIES-5`, 2 KiB stack) then `vTaskStartScheduler()` | `main.c:112-113, 183-188` |
| 3 | In that task: `coex_cli_init()` (shell, example only), then `coex_controller_init()` | `main.c:144-145` |
| 4 | `coex_controller_init()` Wi-Fi part: `wlan_init(wlan_fw_bin, wlan_fw_bin_len)` (firmware to CPU1 over the IMU), `wlan_start(wlan_event_callback)`, then **`vTaskDelay(1500)`** | `controller_coex_nxp.c:429-438` |
| 5 | BLE part (when OT is off): `PLATFORM_InitBle()` -> `PLATFORM_InitControllers(connBle_c)` -> `sb3_fw_reset(BLE_LD_TARGET,...)` loads the CPU2 image, then `PLATFORM_InitHciLink()` | `controller_coex_nxp.c:459-461`; `SDK: middleware/wireless/framework/platform/rw61x/fwk_platform_ble.c:375-420`, `fwk_platform_coex.c:74-100` |
| 6 | Host start is **not** in `main.c`: the shell command `bt.init` ends in `bt_enable(cb)`. The SDK BLE-only beacon example shows the plain call. | `SDK: boards/frdmrw612/edgefast_bluetooth_examples/peripheral_beacon/beacon.c:99` |
| 7 | The init task deletes itself (`vTaskDelete(NULL)`) | `main.c:163-164` |

`controller_coex_nxp.c:447` states that EdgeFast's `controller_init` calls `PLATFORM_InitBle`; calling it earlier, as the example
does, is harmless because the init is guarded by an `initialized` flag (`fwk_platform_ble.c:385-387`).
Build switch: `CONFIG_WIFI=1, CONFIG_BLE=1` in `app_config.cmake` gives `CONFIG_WIFI_BLE_COEX_APP=1`, `CONFIG_DISABLE_BLE=!1`
(`SDK: coex_wifi_edgefast/app_config.cmake`).

### 1.2 Comparison with our firmware today

| Item | Ours (wifi_mqtt base) | `coex_wifi_edgefast` | Consequence |
|---|---|---|---|
| Wi-Fi init | `WPL_Init()` (calls `wlan_init`) then `WPL_Start()` (calls `wlan_start`, waits for the INITIALIZED event), then `WPL_AddNetwork/WPL_Join`, inside our `tlm_task` (`services/tlm_mqtt.c:160-182`; `PRJ: edgefast_wifi/source/wpl_nxp.c:223-289`) | `wlan_init` + `wlan_start` directly | Same two SDK calls, so the BLE start point is "after `WPL_Start` returned OK". No Wi-Fi code change. |
| `configMAX_PRIORITIES` | **5** (`PRJ: source/FreeRTOSConfig.h:45`) | **10** (`SDK: coex_wifi_edgefast/FreeRTOSConfig.h:51`); BLE-only examples also 10 | EdgeFast maps Zephyr priority 1:1 to FreeRTOS (`K_PRIO_COOP(x) = x`, `SDK: middleware/edgefast_bluetooth/source/porting/system_c.h:47`; `thread.c:157-175`). The example config uses BT RX prio 1, HCI TX 2, work queue `MAX-2`, long work queue 10, HCI transport 6 and 8, ECC 10 (`edgefast_bluetooth_config.h`). With 5 levels these are out of range. **Raise to 10 and re-map our task priorities** (risk R2). |
| `configMINIMAL_STACK_SIZE` | 128 words | 1024 words | Only a default for tasks that use it; ours pass explicit sizes. Keep 128, pass explicit sizes to BLE-owned tasks (they use static stacks, below). |
| `configTOTAL_HEAP_SIZE` | **60 KiB** | **300 KiB**; BLE-only beacon and central_ht: 100 KiB | See 1.4. |
| `configTIMER_TASK_STACK_DEPTH` | 128 words | 4096 words | Timer callbacks in EdgeFast / Wi-Fi may need more; measure. |
| `configUSE_TICKLESS_IDLE`, low power | off | on (`APP_LOWPOWER_ENABLED` code path) | Not needed. Keep off. |
| lwIP, mbedTLS | `PRJ: source/lwipopts.h`, our MQTT-only client | same lwIP, wpa_supplicant enterprise, iperf, shell | Do not copy those parts. |

### 1.3 EdgeFast API for broadcast + observe

Headers: `<bluetooth/bluetooth.h>`, `<bluetooth/hci.h>`, `<bluetooth/gap.h>` (`SDK: middleware/edgefast_bluetooth/include/bluetooth/`).
Example including them: `SDK: boards/frdmrw612/edgefast_bluetooth_examples/peripheral_beacon/beacon.c:16-19`.

| Need | API (all verified in the headers) |
|---|---|
| Start host | `int bt_enable(bt_ready_cb_t cb)` (`bluetooth.h:226`) |
| AD element | `struct bt_data`, `BT_DATA_BYTES(type, ...)`, `BT_DATA_MANUFACTURER_DATA` = `0xff` (`gap.h:84`). Same pattern as `beacon.c:33-43`: company ID first (two bytes, little-endian), then payload. |
| Legacy non-connectable advertising | `bt_le_adv_start(const struct bt_le_adv_param *param, const struct bt_data *ad, size_t ad_len, const struct bt_data *sd, size_t sd_len)` (`bluetooth.h:1159`). Parameters: `BT_LE_ADV_PARAM(options, int_min, int_max, NULL)` (`:909`); preset `BT_LE_ADV_NCONN_IDENTITY` (`:972`). Struct fields `id, sid, secondary_max_skip, options, interval_min, interval_max, peer` (`:743-781`). No `BT_LE_ADV_OPT_CONNECTABLE`, no `BT_LE_ADV_OPT_EXT_ADV`. |
| Interval constants (units 0.625 ms) | `BT_GAP_ADV_FAST_INT_MIN_1` 0x30 = 30 ms, `..._MAX_1` 0x60 = 60 ms, `..._MIN_2` 0xA0 = 100 ms, `..._MAX_2` 0xF0 = 150 ms (`gap.h:716-719`). The presets use `_2` (100-150 ms); our burst uses `_1`. |
| Change data without restart | `bt_le_adv_update_data(ad, ad_len, sd, sd_len)` (`bluetooth.h:1175`) |
| Stop | `bt_le_adv_stop()` (`bluetooth.h:1185`) |
| Passive scan | `bt_le_scan_start(const struct bt_le_scan_param *param, bt_le_scan_cb_t cb)` (`:2297`); callback type `void (const bt_addr_le_t *addr, int8_t rssi, uint8_t adv_type, struct net_buf_simple *buf)` (`:1373`). `struct bt_le_scan_param { type, options, interval, window, timeout, interval_coded, window_coded }` (`:2062-2095`); builder `BT_LE_SCAN_PARAM(type, options, interval, window)` (`:2198`). |
| Scan presets | `BT_LE_SCAN_PASSIVE` = passive + `BT_LE_SCAN_OPT_FILTER_DUPLICATE`, interval 0x60 (60 ms), window 0x30 (30 ms) (`:2229`, `gap.h:710-711`). **Do not use it:** the controller drops repeated reports from the same address. Use `BT_LE_SCAN_PARAM(BT_LE_SCAN_TYPE_PASSIVE, BT_LE_SCAN_OPT_NONE, interval, window)`. Alternative with callbacks: `bt_le_scan_cb_register(struct bt_le_scan_cb*)` with `.recv(info, buf)` (`:2152, 2323`). |
| Parse AD | `bt_data_parse(struct net_buf_simple *ad, bool (*func)(struct bt_data*, void*), void *user_data)` (`:2427`); note it consumes `buf`, copy first if needed. |
| Stop scan | `bt_le_scan_stop()` (`:2307`) |

Rules for the receive callback: it runs on the EdgeFast RX/work-queue task (prio `CONFIG_BT_RX_PRIO`); it must only validate length and company ID,
copy 16 bytes and `xQueueSend(q, &pkt, 0)`. No logging with `PRINTF` of long lines, no blocking.

### 1.4 Memory

**Facts (all from our own map and logs):**

| Item | Value | Source |
|---|---|---|
| SRAM | 0x130000 = 1216 KiB | `PRJ: Debug/..._memory.ld` (SRAM length) |
| Used by the image (`.data` 0x1772C + `.wlan_data` 0xF963 + `.bss` 0x36520) | ends at 0x2005D5C0 = 373 KiB | `PRJ: Debug/V2V_IOT_wifi_mqtt.map` lines 80711, 82334, 82393, 83326 |
| FreeRTOS heap `ucHeap` (heap_4, static array in `.bss`) | 0xF000 = 60 KiB (`configTOTAL_HEAP_SIZE` 60*1024) | map line 82903; `PRJ: source/FreeRTOSConfig.h:71` |
| Unused SRAM between `.heap2stackfill` (0x2005DDC0) and `.stack` (0x2012FC00) | **0xD1E40 = 859,712 B (about 840 KiB)** | map lines 83326-83339 |
| Heap free before tasks | 61,248 B (of 61,440) | log line `heap: before tasks free=61248` (RW612 session, `app/main_mp2.c:933`) |
| Heap free after sense + tlm tasks and queues | 49,976 B | log line `boot: ... heap_free=49976` (`main_mp2.c:948`) |
| Heap minimum ever, Wi-Fi + MQTT running | 7.6 KB (ARQUITECTURA section 9), 8,128 B in the 12-minute run of 2026-11-25 (`docs/project-notes.md`, 2026-11-25) | log field `heap_min` |
| LCD task | 384 words = 1,536 B stack + TCB, created last (`app_config_mp2.h:APP_LCD_STACK_WORDS`) | the "after lcd task" heap line is not recorded anywhere in the repo yet |
| lwIP pbuf pool 40 x 1580 B = 63,200 B, TCP window, etc. | in `.bss` (static), **not** in the FreeRTOS heap | `PRJ: source/lwipopts.h:277, 290` |

So Wi-Fi/MQTT already consumes about 50 KB - 8 KB = **about 42 KB of heap at its peak** after boot, on top of 11 KB for our tasks.
There is no room for BLE in 60 KiB.

**What BLE needs.** No indexed document gives the number (the host core is a precompiled library, `edgefast_bluetooth/lib`;
the NXP guides in `docs/txt/ug10171` cover demos, not memory). What the sources do show:

- BLE stacks that are *static* (in `.bss`, not heap): EdgeFast `K_KERNEL_STACK_DEFINE` is a plain array (`SDK: middleware/edgefast_bluetooth/source/porting/thread/thread.h:59`),
  tasks are `xTaskCreateStatic` (`thread.c:175`). Sizes from the coex config, in bytes: RX 2,500, work queue 4,096 (`CONFIG_WORK_QUEUE_TASK_STACK_SIZE`), long work queue 1,300,
  HCI TX 1,024, ECC 1,100, HCI transport RX/TX 512 each: about **11 KB of `.bss`**, 0 of heap.
- Buffer pools are static too (`NET_BUF_POOL_DEFINE`, `net/buf.h:1204`): coex config has 10 event buffers x 255 B, 3 discardable x 255 B, 6 ACL RX x 69 B, 3 ACL TX x 27 B, 2 command x 65 B.
- Heap users: Ethermind via `OSA_MemoryAllocate` -> `pvPortMalloc` (`PRJ: component/osa/fsl_os_abstraction_free_rtos.c:142-146`), the FreeRTOS objects (queues, semaphores), the Wi-Fi/BLE IMU adapter, settings.
- Reference sizes NXP chose: BLE-only examples **100 KiB** heap, coex example **300 KiB** heap (`SDK: ...peripheral_beacon/FreeRTOSConfig.h:65`, `central_ht/FreeRTOSConfig.h:65`, `coex_wifi_edgefast/FreeRTOSConfig.h:76`). The coex number includes the shell, wpa_supplicant enterprise, iperf and USB host, which we will not have.

**Verdict: 60 KiB is not enough and cannot be rescued by trimming alone; raise the heap.** Not documented: the real BLE heap draw. It is measured in step 3 (section 7).

**Options, in the order to apply them:**

| # | Option | Gain | Trade-off |
|---|---|---|---|
| M1 | **Raise `configTOTAL_HEAP_SIZE` to 160 KiB** (`PRJ: source/FreeRTOSConfig.h:71`; the heap array is static, so the linker just places it in the 840 KiB gap). Then read `heap_min` and tune down or up. | +100 KiB | Costs only SRAM we do not use. Image `.bss` grows. Verify the map afterwards. Hard limit is the 840 KiB gap; 300 KiB (coex value) also fits. |
| M2 | Keep the BLE feature set minimal: broadcaster + observer only. Start from the coex config, then try `CONFIG_BT_CONN=0`, `CONFIG_BT_SMP=0`, `CONFIG_BT_ECC=0`, `CONFIG_BT_SETTINGS=0`, `CONFIG_BT_PERIPHERAL/CENTRAL=0`, `CONFIG_BT_MAX_CONN=0` (compare `peripheral_beacon/edgefast_bluetooth_config.h`, which already has SMP and CENTRAL off). | smaller static pools and fewer tasks | The Ethermind library is precompiled, so some of this only trims static memory. Each flag change must be rebuilt and boot-tested; SETTINGS/SMP may be required by `bt_enable` in this port (to validate). |
| M3 | Trim task stacks using measured high-water marks: `APP_SENSE_STACK_WORDS` 1024, `APP_TLM_STACK_WORDS` 1536, `APP_LCD_STACK_WORDS` 384 are all marked ASSUMPTION in `app/app_config_mp2.h`. `INCLUDE_uxTaskGetStackHighWaterMark` is compiled out today (comment at `main_mp2.c:889`); enable it for one measuring run. | up to a few KB | Overflow risk if cut too far; keep 25 % margin. Gain is small compared with M1. |
| M4 | LCD task: it costs 1.5 KB stack + TCB; set `APP_ENABLE_LCD 0` only to confirm an out-of-memory theory. | about 1.7 KB | Loses the demo display ("received via BLE" is shown there). Not recommended as a fix. |
| M5 | lwIP: MQTT uses one TCP connection, but `MAX_SOCKETS_TCP 8`, `PBUF_POOL_SIZE 40`, `MEMP_NUM_TCP_SEG 48`, `TCP_WND 15 x MSS` are the SDK defaults (`PRJ: source/lwipopts.h:40, 223, 277, 389`). These pools are in `.bss`, so shrinking them does **not** free heap; it only frees `.bss`. | none for the heap | Do not touch: it is the configuration that gave 3082/3082 messages (ARQUITECTURA section 3). Listed so nobody wastes time on it. |
| M6 | Telemetry rate: heap draw by MQTT is transient (buffers per publish). Lower `APP_TLM_PERIOD_MS` (200 ms) during BLE bursts only if M1 is not enough. | small | Dashboard gets fewer points; ties to risk R5. |

### 1.5 Files, components and settings to add to `V2V_IOT/wifi_mqtt`

**Recommendation: keep `wifi_mqtt` as the base and add the BLE stack to it** (our Wi-Fi/MQTT configuration is the one with the measured results; we use `WPL_*`, which the coex example does not include). The fallback is the reverse: start a new project from `coex_wifi_edgefast`, delete the shell/CLI/iperf/USB parts and port our `app/ services/ board/ firmware/common`; that keeps NXP's tested config but costs a re-validation of Wi-Fi/MQTT. Decide in step 2 if the first build does not link.

**Components to add** (names from the example manifest `SDK: coex_wifi_edgefast/coex_wifi_edgefast_v3_15.xml`, `definition extID`; the ones not already in `wifi_mqtt`):

- EdgeFast BLE host: `middleware.edgefast_bluetooth.pal`, `.common.ethermind`, `.extension.common.ethermind`, `.config.ethermind`, `.ble.ethermind`, `.ble.ethermind.lib`, `.pal.crypto.ethermind`, `.crypto.psa`, `.pal.platform.ethermind`, `.pal.host_msd_fatfs.ethermind` (+ `.config`), `.pal.db_gen.ethermind`, `.porting` (+ `_DEPEND_ANYOF_OPTION_1`, `.work_queue`, `.toolchain`, `.net`, `.list`, `.atomic`), `.common.ethermind.hci_platform`, `.rw610.controller`.
- Not needed (shell and demo profiles): `.profile.hrs`, `.profile.bas`, `.shell_ble`, `.shell_ble.power_switch`, `coex_shell`, `wifi.cli`, `iperf`.
- Platform glue: `middleware.wireless.framework` (+ `.platform.ble`, `.platform.coex`, `.platform.rw61x`, `.platform`, `.platform.rng`, `.function_lib`, `.workq`, `.lowpower*` as dependencies), `component.mem_manager` + `_freertos`, `component.rng_adapter_interface`, `component.software_rng_adapter`, `component.timer_manager`, `component.common_task`, `component.wireless_imu_adapter` (already used by Wi-Fi), `driver.conn_fwloader` (+ `.fw_bin`; already present, `PRJ: component/conn_fwloader`), `component.power_manager_framework`, `middleware.secure_storage*`, `middleware.littlefs` (settings), `component.psa_crypto_driver*`, `middleware.mbedtls3x` PSA parts (needed by `crypto.psa`).
- `host_msd_fatfs` pulls in `middleware.usb.*` and `middleware.fatfs` in the example manifest. This looks like a BLE-snoop-to-USB-disk feature (`CONFIG_BT_HOST_USB_ENABLE` is commented out in the config). **To validate in step 2:** whether the BLE library links without those; if not, they are added and not used.

**Files and settings:**

1. `source/edgefast_bluetooth_config.h` (new, copied from `SDK: coex_wifi_edgefast/edgefast_bluetooth_config.h`) and `source/app_bluetooth_config.h` (one `#include`). Start identical to NXP, then apply M2.
2. `source/FreeRTOSConfig.h`: `configMAX_PRIORITIES` 5 -> 10; `configTOTAL_HEAP_SIZE` 60 KiB -> 160 KiB; `configTIMER_TASK_STACK_DEPTH` larger (start at 1024 words); `configUSE_COUNTING_SEMAPHORES 1`, `configSUPPORT_STATIC_ALLOCATION 1` (needed by `xTaskCreateStatic`, `SDK: coex_wifi_edgefast/FreeRTOSConfig.h:74`); `configCHECK_FOR_STACK_OVERFLOW 2` is worth keeping during bring-up (`:82`). Then re-check every task priority in `app/app_config_mp2.h` and the "Priorities" section of `firmware/rw612-node/README.md` (Wi-Fi tasks 3, tcpip 2, timer 4, sense 4, tlm 1 today).
3. `source/fsl_os_abstraction_config.h`: compare with the coex copy (`gMainThreadStackSize_c`, `FSL_OSA_TASK_ENABLE`).
4. `source/app_config.h`-style macros (our project has none today; the coex example's `app_config.h` has): `CONFIG_WIFI_BLE_COEX_APP=1`, `CONFIG_DISABLE_BLE=0`, `CONFIG_OT_CLI=0`, `WIFI_BOARD_FRDM_RW61X`, `RW612_SERIES`, `CONFIG_COEX_APP=1` (so the app defines `vApplicationIdleHook` if needed), `CONFIG_SOC_SERIES_RW6XX_REVISION_A2=1`. Do **not** define `gPlatformMonolithicApp_d` (see next paragraph).
5. `component/wifi_bt_module` `wifi_bt_module_config.h` already selects the FRDM-RW61X board (project already builds Wi-Fi).
6. Linker: the example ships `linkscripts/*.ldt` and `coex_wifi_edgefast` memory regions identical to ours; no new region is needed. Check the map after M1.
7. New source files (our layers, section 3): `services/v2v_ble.c/.h`, `board/board_ble.c/.h` (only place that includes `bluetooth/*.h`, `fwk_*`, `fsl_*`).

**Controller firmware image (CPU2).** The example has two modes (`SDK: coex_wifi_edgefast/example_board_readme.md`, "Build and flash"):

- *Monolithic* (default in the example): the images are linked into the application (`fw_cpu1`, `fw_cpu2_ble` arrays, `PRJ: component/conn_fwloader/fw_bin/rw61x/rw61x_cpu1.c`, `rw61x_cpu2.c`) and no separate flashing is needed.
- *Non-monolithic*: flash the image by hand: `loadbin rw61x_sb_wifi_a2.bin,0x08400000` (CPU1 Wi-Fi) and `loadbin rw61x_sb_ble_a2.bin,0x08540000` (CPU2 BLE) (`SDK` example readme above; `PRJ: component/conn_fwloader/readme.txt` steps 2-4). The loader then downloads CPU1/CPU2 firmware at power-on.

**Our project is non-monolithic for Wi-Fi today:** `wlan_fw_bin` is a null pointer in `wlan.c` because `CONFIG_MONOLITHIC_WIFI` is not defined (`PRJ: wifi/wlcmgr/wlan.c:156-162`; map line 82411). So the Wi-Fi image already lives in flash at 0x08400000 (assumption: this is how Joshua's boards were set up; confirm in step 1 by reading flash). **Recommendation: also non-monolithic for BLE**, i.e. flash `rw61x_sb_ble_a2.bin` (257,196 B; `rw61x_sb_ble_a2_compressed.bin` is 165,216 B; both are in `PRJ: component/conn_fwloader/fw_bin/rw61x/`) once at 0x08540000 and leave `gPlatformMonolithicApp_d` undefined, so `BLE_LD_TARGET = LOAD_BLE_FIRMWARE` and `BLE_FW_ADDRESS = 0` (`SDK: middleware/wireless/framework/platform/rw61x/fwk_platform_coex.c:19-52`). Reason: monolithic needs the `.bin.inc` generation step (a CMake step of the west build) which our IDE project does not have, and mixing monolithic BLE with non-monolithic Wi-Fi is not shown in any example. Cost: one extra flashing step per board (Joshua's hands, one board at a time). Use the image whose compression matches the loader; the Wi-Fi image already in flash tells which (uncompressed `rw61x_sb_*_a2.bin` per the readme; compressed variants are only used by the monolithic build when `CONFIG_UNCOMPRESSED_FIRMWARE` is 0, `rw61x_cpu2.c:21-25`; to validate).

### 1.6 RW612 start-up order we will implement

`main()` unchanged until the scheduler. In `tlm_task`, `tlm_mqtt_wifi_join()` runs first and the task **deletes itself if Wi-Fi fails** (`app/main_mp2.c:707-712`). BLE must not depend on that, so BLE gets its **own task** `v2v_ble` (priority 1-2, 1 KiB-2 KiB stack, from the heap), started from `main()` like the others:

1. wait until `WPL_Start` has returned OK (a flag set by `services/tlm_mqtt.c` after `WPL_Start`, `tlm_mqtt.c:166`) **or** until a 10 s timeout; the SDK waits 1500 ticks after `wlan_start` (`controller_coex_nxp.c:437`), reproduce that. If Wi-Fi never comes up, BLE still starts after the timeout (BLE must not depend on the broker or on Wi-Fi: ARQUITECTURA principle 1);
2. `PLATFORM_InitBle()` is implicit in `bt_enable`; call `bt_enable(ready_cb)`;
3. in `ready_cb`: `bt_le_scan_start(passive, no duplicate filter)`; log `ble: ready heap=...`;
4. loop: wait on a TX queue; on an event, run the advertising burst (section 4.3).

---

## 2. ESP32 (node B, Arduino core 3.3.8)

### 2.1 Coexistence

- The prebuilt libraries of core 3.3.8 (IDF v5.5.4) have Bluetooth, Bluedroid, dual-mode controller and **software Wi-Fi/BLE coexistence enabled**: `CONFIG_BT_ENABLED=y`, `CONFIG_BT_BLUEDROID_ENABLED=y`, `# CONFIG_BT_NIMBLE_ENABLED is not set`, `CONFIG_BTDM_CTRL_MODE_BTDM=y`, `CONFIG_ESP_COEX_SW_COEXIST_ENABLE=y`, `CONFIG_BTDM_CTRL_FULL_SCAN_SUPPORTED=y` (`ARD: tools/esp32-libs/3.3.8/sdkconfig:621-626, 725, 768, 1121`; `versions.txt` = IDF v5.5.4). Nothing to rebuild.
- Espressif's RF coexistence guide: time-division between Wi-Fi, BT and BLE; Wi-Fi may interrupt a BLE scan, and `CONFIG_BTDM_CTRL_FULL_SCAN_SUPPORTED` lets BLE reacquire the radio within the window; keep connectionless power-save window/interval at defaults; run Wi-Fi and BT on different CPUs when possible ([IDF RF Coexistence, v5.5.4](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32/api-guides/coexist.html), summarised by the search result; not read page by page).
- `esp_coex_preference_set(ESP_COEX_PREFER_BALANCE | PREFER_BT | PREFER_WIFI)` exists (`ARD: tools/esp32-libs/3.3.8/include/esp_coex/include/esp_coexist.h:26-28,126`). Default left alone first; `PREFER_BT` is the first knob if BLE reception misses (risk R4).

### 2.2 Which BLE library: built-in `BLE` (Bluedroid) now, NimBLE only if flash is a problem

| | Built-in `BLE` library (Bluedroid) | NimBLE-Arduino |
|---|---|---|
| Availability | Ships with the core, no install (`ARD: hardware/esp32/3.3.8/libraries/BLE`, version 3.3.8). Matches "no library to install" policy of the node (README). | Third-party library, not installed on the team laptop (not in `%LOCALAPPDATA%\Arduino15\libraries`). Untested here. |
| Stack in prebuilt libs | Bluedroid is the enabled host (`sdkconfig:622`). | The prebuilt host is Bluedroid; NimBLE-Arduino brings its own host sources on top of the IDF controller. Footprint advantage is well known but **not measured here**. |
| Flash | **+726 KB measured** (below). | Expected clearly smaller (to validate). |
| API for our need | `BLEDevice::init`, `BLEAdvertising::setAdvertisementData(BLEAdvertisementData)` with `setManufacturerData(String)` (`BLEAdvertising.h:130`), `BLEScan::setActiveScan(false)`, `setInterval(ms)`, `setWindow(ms)`, `setAdvertisedDeviceCallbacks(cb, wantDuplicates)`, `start(duration, cb, is_continue)` (`BLEScan.h:133-138`), `BLEAdvertisedDevice::haveManufacturerData()/getManufacturerData()` (`BLEAdvertisedDevice.h:101,128`). | similar |
| Gotcha | `setAdvertisedDeviceCallbacks(cb, **wantDuplicates=true**)` is required, or the stack suppresses repeated reports from the same address and a second alert would be lost. | n/a |

**Decision: built-in `BLE` (Bluedroid)** because it is already in the core and the repo policy is to avoid extra libraries, **and** ask Joshua to approve the partition change below. If he does not want to lose the default partition layout, the alternative is NimBLE-Arduino, which needs a measured build first (that is a question in the report).

### 2.3 Flash, RAM and partition impact

Measured with `arduino-cli compile --fqbn esp32:esp32:esp32` using the committed node B tree at HEAD `8820323` (simulated speed, DHT, HC-SR04, TPS, five sensor topics; **no LCD code yet**, `LCD_ENABLE` is only a config macro) with `config.example.h` as `config.h` (no secrets) and a stub `DHT.h` (the Adafruit DHT library is not installed on this machine, so the real DHT library adds a few KB the figures lack). Builds ran in the scratchpad; nothing in the repo was touched.

| Build | Flash (program storage) | Static RAM |
|---|---|---|
| Node B at HEAD, no BLE, default partition (app 1,310,720 B) | **1,055,519 B (80 %)** | 48,596 B (14 %) |
| Same + BLE probe (advertise 16 B manufacturer data, passive scan with callback), default partition | **1,781,994 B (135 %): does not fit** (`text section exceeds available space in board`) | 63,952 B (19 %) |
| Same + BLE, `PartitionScheme=huge_app` (app 3,145,728 B, no OTA) | 1,782,010 B (**56 %**) | 63,952 B |
| Same + BLE, `PartitionScheme=no_ota` (app 2,097,152 B) | 1,782,010 B (84 %) | 63,952 B |

So BLE costs **+726,491 B of flash and +15,356 B of static RAM**. The default scheme overflows; the node uses no OTA today (`Preferences` only), so `huge_app` (3 MB app, 0xE0000 SPIFFS, no OTA slot; `ARD: tools/partitions/huge_app.csv`) or `no_ota` loses nothing in use. The LCD library (D4, I2C) and the real DHT library add a small amount (to measure when node B lands them). The board has 4 MB flash (`ARD: boards.txt: esp32.build.flash_size=4MB`); the exact dev-kit flash is TBD in `hardware/bom.md`, so **`huge_app` needs a flash-size check on the real board** (first step).
Heap at run time: Bluedroid takes tens of KB of heap at `BLEDevice::init` (to measure with `ESP.getFreeHeap()` before/after; the node has 327,680 B of DRAM, 263,728 B free after BLE by the build report).

### 2.4 Does `WiFi.setTxPower(8.5 dBm)` interact with BLE?

- `WiFi.setTxPower((wifi_power_t)WIFI_TX_POWER_DBM_X4)` (34 = 8.5 dBm, `node_net.cpp:441`) sets **Wi-Fi** TX power only; BLE has its own power setting. The prebuilt libs do not tie them together in anything we found.
- There is an **indirect** interaction: the coexistence arbiter shares the one radio in time, and our Wi-Fi settings change how much time Wi-Fi needs: `WiFi.setSleep(false)` (`node_net.cpp:414`, no modem sleep) keeps Wi-Fi awake all the time, and the 8.5 dBm choice was a workaround for TCP stalls (README, "ESP-IDF esp-mqtt"). With modem sleep off, BLE scan windows have the least free air time (risk R6).
- Not found in the indexed sources whether the IDF forbids `WIFI_PS_NONE` with BT enabled (the search result for that question was inconclusive). Plan: first test with `setSleep(false)` unchanged, count missed bursts; if bursts are lost, try `WiFi.setSleep(WIFI_PS_MIN_MODEM)` as the documented knob.
- Scan duty on node B: interval/window as in section 4.4.

---

## 3. Where the code goes

### 3.1 RW612 (ADR-0005 layering, golden rule 6)

| Layer | File | Content |
|---|---|---|
| `firmware/common/` | `v2v_adv.h/.c` (new, pure C, unit-tested) | pack/unpack `v2v_packet_t` <-> advertising manufacturer payload (company ID, length, version, CRC check), `v2v_adv_to_cmd()` (build an `alert_cmd_t` from a packet), `v2v_adv_from_alert()`. No SDK, no RTOS. Test: `tests/unit/test_v2v_adv.c`. |
| `board/` | `board_ble.c/.h` | **only place** with `#include <bluetooth/...>` and `fwk_*`: `board_ble_init(rx_cb)`, `board_ble_adv_burst(const uint8_t *payload, len, burst_ms)`, `board_ble_adv_stop()`. (Golden rule 6 names `fsl_*`; the EdgeFast headers are a different SDK component, but keeping them in `board/` is the same intent and is the rule we follow; flag in the report if Joshua prefers `drivers/`.) |
| `services/` | `v2v_ble.c/.h` (replaces the GATT-oriented line in `services/README.md`) | task `v2v_ble`: owns TX queue + RX queue, the burst state machine, the BLE counters; `v2v_ble_tx(type, severity, clear)`, `v2v_ble_rx_poll(alert_cmd_t*)`, `v2v_ble_stats()`. |
| `app/` | `main_mp2.c` | start the task; hook in the **sense** task (below). |

**TX hook:** the sense task already detects "new alert" at `main_mp2.c:455-460` (`alert_event_t` -> `s_alert_q` for the MQTT mirror). Add `v2v_ble_tx(alert.type, alert.severity, false)` at the same place, plus `v2v_ble_tx(last_type, last_sev, true)` when the local alert goes back to `NONE`. Non-blocking (`xQueueSend(..., 0)`), like the mirror. A **remote** alert (MQTT cmd or BLE) never transmits: same no-loop rule as DEC-013 (`interfaces/mqtt-topics.md:189`).

**RX hook (important):** do **not** route BLE through `tlm_task`/`handle_commands()`. `tlm_task` first joins Wi-Fi and exits when that fails, and the BLE path must work with the broker or the Wi-Fi down (`main_mp2.c:707-712`). Instead the **sense task** (priority 4, always running) drains `v2v_ble_rx_poll()` next to the existing `s_remote_q` drain (`main_mp2.c:513-518`), de-duplicates with its **own** `alert_cmd_dedupe_t` instance, and calls `alert_actuation_remote()` (`services/alert_actuation.c:22`), the same function the MQTT cmd path ends in. Mapping `v2v_packet_t` -> `alert_cmd_t`:

| `alert_cmd_t` field | Value |
|---|---|
| `kind` | `ALERT_CMD_ALERT`, or `ALERT_CMD_CLEAR` when `V2V_FLAG_CLEAR` is set |
| `origin` | fixed text per BLE `node_id`: `"ble-rw612-a"` for `0x0001`, `"ble-esp32-b"` for `0x0002` (matches `^[a-z0-9-]{1,32}$`; the `ble-` prefix keeps BLE and MQTT sequence spaces apart: BLE seq is uint16, MQTT seq is uint32) |
| `seq` | `pkt.seq` |
| `alert_type`, `severity` | from the packet |
| `duration_ms` | `ALERT_CMD_DURATION_DEFAULT_MS` (3000; the packet has no duration) |
| `source_node` | `"rw612-a"` / `"esp32-b"` (mapping table in `interfaces/README.md`) |

Unknown `node_id`, own `node_id` (our own burst heard back is impossible, but a second board with the same id is), bad version, bad CRC: drop and count.

### 3.2 ESP32

| File | Content |
|---|---|
| `firmware/esp32-node/esp32-node/node_ble.h/.cpp` (new) | `ble_init()`, `ble_tx(type, severity, clear)`, `ble_poll(ble_pkt_t*)`, counters. Uses the built-in `BLE` library. Callback only copies 16 bytes into a small ring (no `Serial`, no `String` in the callback beyond what the library already allocates). |
| `src/v2v_adv.h/.c` | AUTO-GENERATED copy of `firmware/common/v2v_adv` through `tools/sync_protocol.py` (add the two files to its list, as was done for `speed_model`, commit `b1a632b`). Never edited by hand. |
| `esp32-node.ino` | `ble_init()` after `net_init()` (BLE init order vs Wi-Fi: Wi-Fi first, as the coex guide implies); in the loop: drain `ble_poll()` next to `net_cmd_poll()` (`esp32-node.ino:318-335`) and call `io_remote_alert(&ra, dur, now)` / `io_remote_clear(now)`, exactly the lines the MQTT cmd already uses; in `raise_alert()` call `ble_tx(...)` for local alerts only. Own dedupe instance (origin `"ble-rw612-a"`), `alert_cmd_dedupe_*` from `firmware/common` (copy exists via `alert_logic`; add `alert_cmd` to the sync list if it is not synced yet: it is not in `src/` today). |
| `config.example.h` | `BLE_ENABLE 1` switch (0 = no BLE code at all, as `LCD_ENABLE` does), burst and scan parameters. |

### 3.3 Showing "received via BLE" so the demo proves the broker was not used

- **Serial log, both nodes:** a distinct line per event, `ble: rx alert hard_brake critical seq=17 from=rw612-a rssi=-52 age=` and `ble: tx burst ...`; plus counters in the 1 Hz status line: `ble_rx`, `ble_ok`, `ble_dup`, `ble_bad`, `ble_tx`, `ble_missed_q`. The existing `cmd_*` counters stay MQTT-only, so the two paths are distinguishable in one line.
- **LCD (node A, 16x2):** while a remote alert is active and its source is BLE, row 2 shows `BLE hard_brake` (and `MQTT ...` for a cmd). Needs `lcd_text` in `firmware/common` to get a "source" argument (unit-tested); the same for node B when its LCD lands. Actuator patterns stay DEC-004.
- **Telemetry:** new optional integer fields `ble_rx` and `ble_tx` (cumulative counters) in `telemetry` (schema change, section 5.2); the dashboard can show them but **the proof with the broker off is the LCD + serial + buzzer**, because the dashboard sees nothing then.
- **Proof protocol for the demo:** stop Mosquitto on the Pi, confirm in both serial logs that `mq=0` (node A) / `mqtt=0` (node B), trigger the alert, show the `ble: rx` line and the LCD text.
- The DEC-014 dashboard relay must be **off** in BLE tests (otherwise the broker also delivers the alert and the test proves nothing): the relay uses origin `dashboard`, so the two paths would not even be deduplicated against each other.

---

## 4. Contract first (to be done in step 0, before any code)

I describe the changes; **`interfaces/` is not edited by this plan.**

### 4.1 `interfaces/ble-gatt.md` -> `interfaces/ble-adv.md` (rename; update links in `interfaces/README.md`, `docs/ARQUITECTURA.md` section 4, ADR-0006 follow-up)

The GATT content (UUID base `2b7b0001-...`, Alert and NodeInfo characteristics, roles table) is removed from the contract and moved to a short "Superseded" note (ADR-0006). New content:

1. **Transport:** BLE 4.x legacy advertising, PDU type `ADV_NONCONN_IND` (non-connectable, non-scannable, no scan response), 1M PHY, all three advertising channels. No connection, no pairing, no extended advertising (`BT_LE_ADV_OPT_EXT_ADV` off).
2. **AD structure:** one *Manufacturer Specific Data* element (AD type `0xFF`, `SDK gap.h:84`):

   | Offset | Size | Field |
   |---|---|---|
   | 0 | 1 | AD length = 19 (type + company ID + 16) |
   | 1 | 1 | AD type `0xFF` |
   | 2 | 2 | Company ID, little-endian. **`0xFFFF` = ASSUMPTION for testing** (below) |
   | 4 | 16 | `v2v_packet_t` exactly as in `v2v_protocol.h` (little-endian) |

   Total 20 bytes of the 31 allowed in a legacy PDU. A flags element (3 bytes) is optional for non-connectable advertising; leave it out (23 bytes would also fit). Receivers accept the element anywhere in the payload (parse with `bt_data_parse` / Arduino `getManufacturerData`), check company ID, length 18 (company ID + packet), `version` major, and `node_id`.
3. **Company ID:** `0xFFFF`. Source check: a Nordic Semiconductor support thread and a second one state that 0xFFFF is reserved for testing and interoperability testing before a company ID is assigned and must not ship in end products ([Nordic DevZone, "advertising manufacturing specific data without company id"](https://devzone.nordicsemi.com/f/nordic-q-a/24449/advertising-manufacturing-specific-data-without-company-id/96257), [Nordic DevZone, "is it mandatory to send the manufacturing id"](https://devzone.nordicsemi.com/f/nordic-q-a/7424/is-it-mandatory-to-send-the-send-the-manufacturing-id-in-the-ble-advertising-packet)). **These are secondary sources; the primary one is the Bluetooth SIG "Assigned Numbers - Company Identifiers" and Core Specification Supplement Part A (the first two octets of Manufacturer Specific Data are a company identifier), which I could not fetch in this investigation.** For a school demo it is acceptable; keep it a single `#define V2V_BLE_COMPANY_ID` so it can change.
4. **Burst timing (to validate):**
   - Trigger: alert start (`alert_type != NONE`) and alert end (`V2V_FLAG_CLEAR`).
   - On trigger: advertise with `BT_GAP_ADV_FAST_INT_MIN_1/MAX_1` (30-60 ms, `gap.h:716-717`) for **`V2V_BLE_BURST_MS` = 1000 ms**, then `bt_le_adv_stop()`. That is about 16-30 advertising events, each on three channels.
   - The burst repeats the **same** `(node_id, seq)` so the receiver dedupes; one `seq` per alert start and one per clear.
   - If a new event happens during a burst: update the payload (`bt_le_adv_update_data`), new `seq`, restart the 1 s timer.
   - Between bursts the node is silent (no continuous advertising), so the radio time goes to Wi-Fi. Option to consider after the first test: a low-rate keepalive re-announce of an *active* alert every 500 ms, so a receiver that missed the burst still gets it (not in the first version, because the alert duration is 3 s on the receiver).
   - ASSUMPTION: the minimum legal interval for non-connectable advertising is the 20 ms of Core 5.x (the SDK's own minimum constant is 30 ms); we stay at 30-60 ms.
5. **Scan:** passive, continuous in the background: interval 100 ms, window 50 ms to start (Wi-Fi coexistence leaves gaps), no duplicate filtering (`BT_LE_SCAN_OPT_NONE`; Arduino `wantDuplicates=true`). With a 30-60 ms advertising interval over 1 s, a 50 % window gives each burst more than 10 chances. Tune up toward `window == interval` (`BT_LE_SCAN_PASSIVE_CONTINUOUS`, `bluetooth.h:2240`) only if tests lose bursts.
6. **Receive rules:** drop on bad company ID, length, version major, unknown/own `node_id`; if `V2V_FLAG_CRC_PRESENT`, drop on bad CRC; dedupe by `(node_id, seq)`; 16 slots like `alert_cmd_dedupe_t`; apply as a remote alert with duration 3000 ms; a clear packet clears; a received alert never causes a transmission.
7. **Sequence start:** `seq` starts from a random 16-bit value at boot (RW612: from the TRNG or `board_time_ms()`; ESP32: `esp_random()`), because a node that reboots and restarts at 0 would be dropped by the other node's dedupe table (16 slots) as "already seen" (risk R7). Documented in the contract.
8. **Identifier mapping** stays: `rw612-a` = `0x0001`, `esp32-b` = `0x0002` (`interfaces/README.md`).
9. **Open items kept as "to validate":** end-to-end latency (REQ-NF-001), miss rate under Wi-Fi load, security (none: adverts are unauthenticated; the CRC is integrity only, not authentication; document before any public demo).

### 4.2 `interfaces/c/v2v_protocol.h`

Header comment points to `ble-adv.md` instead of `ble-gatt.md`. Additions, wire format of the 16 bytes **unchanged**:

- `#define V2V_FLAG_CLEAR 0x02u` (bit 1 of `flags`: this packet ends the alert in `alert_type`; `alert_type` must then be the alert that ended, not `NONE`).
- `#define V2V_BLE_COMPANY_ID 0xFFFFu`, `#define V2V_BLE_AD_TYPE_MFR 0xFFu`, `#define V2V_BLE_ADV_PAYLOAD_LEN 16u`, `#define V2V_BLE_BURST_MS 1000u`, `#define V2V_BLE_SEQ_START_RANDOM` documentation only.
- `V2V_ALERT_NONE` comment: still "never transmitted".
- Remove `v2v_node_info_t` and `V2V_CAP_*`? **Not in this change** (nothing uses them; deleting is a separate cleanup question for Joshua). The NodeInfo characteristic text goes away with the GATT section.
- Version bump: `V2V_PROTOCOL_VERSION_MINOR` 1 -> 2 (new flag meaning), so a receiver can tell. Header copy for the ESP32 is regenerated by `tools/sync_protocol.py` (CI fails on a stale copy).

### 4.3 Other contract files

- `interfaces/mqtt-topics.md` + `payload.schema.json`: optional integer fields `ble_rx`, `ble_tx` in `telemetry` (cumulative since boot, both nodes). The schema has no `additionalProperties` restriction issue to check (to verify when editing). Contract version v0.5. Nothing else in the MQTT contract changes: BLE alerts are not mirrored by the receiver (no loops), and the sender's existing `alert` mirror already covers the history.
- `docs/ARQUITECTURA.md` section 4 row "Nodo <-> nodo (V2V)" and section 6 (ADR-0006 row, a new D6 for the partition change if approved); a dated line in `docs/project-notes.md`; ADR-0006 "Follow-up" ticked.
- A new ADR is **not** needed for the format (ADR-0006 covers it); one is needed only if Joshua picks NimBLE or a company ID other than `0xFFFF` (question to Joshua).

---

## 5. Test plan

All timings and rates are "(target, to validate)" until measured.

| # | Test | Method | Pass criterion |
|---|---|---|---|
| T0 | Unit tests | `make -C tests/unit` for `v2v_adv` (round trip, bad company ID, bad length, bad CRC, clear flag, node id mapping, dedupe across reboot seq) | all pass; 134/134 existing stay green |
| T1 | **Broker off, A -> B** | Stop Mosquitto on the Pi (`sudo systemctl stop mosquitto`, Joshua; the AP stays up so both nodes keep Wi-Fi but have no broker). Dashboard relay **off**. Press the brake pot hard on A. Serial of both. | A logs `ble: tx`, B logs `ble: rx ... from=rw612-a` and `mqtt=0`, B's LED/buzzer shows the alert pattern, B LCD shows `BLE`; clear arrives when A's alert ends; **no `cmd:` line on B**. Repeat 20 times: expect 20/20 (target, to validate). |
| T1b | **Broker off, B -> A** | Same with the ESP32: pot hard press (or BOOT = `manual`). | mirror of T1 on A, `ble: rx ... from=esp32-b`, `mq=0`. |
| T1c | Also with the Wi-Fi AP off | `pi-mode` home, or power the Pi down. | BLE alerts still work; node A's `tlm_task` exited or retries, sense task unaffected. |
| T2 | **Latency, rough** | Both nodes toggle a spare GPIO: A at "alert raised" (in the sense task), B at "remote alert applied". Two-channel scope or logic analyzer on a common ground; 30 events per direction; report median, p95, max. Fallback without instruments: PC-timestamped serial lines of both boards (+-ms to tens of ms accuracy, state it). | Median under 300 ms and max under 1.5 s (target, to validate; depends on burst 30-60 ms and the 50 % scan window). The old GATT design had no number either. |
| T3 | **10 min Wi-Fi + BLE together, no MQTT gaps** | Broker on. Both nodes publish at the normal 5 Hz + 2 Hz topics; every 20 s a scripted BLE alert in each direction (RW612: a build-time self-test `APP_BLE_SELFTEST_PERIOD_S`; ESP32: same via a `config.h` macro). `mosquitto_sub -F` capture for 10 min (as the 25-nov runs). | Baseline to match: 3082/3082 msgs on Familia_CM in 10 min, 925/925 in 3 min at 4.97 msg/s on V2V-PIT (ARQUITECTURA section 3). Pass: **0 `seq` gaps, 0 `offline`, `pub_err` not higher than the no-BLE run (3 of 2455 incl. one deliberate Pi reboot)**, and every scripted alert received (30/30 per direction, target, to validate). Run the same capture with BLE disabled right before, same location, same Pi mode. |
| T4 | **Heap minimum before and after BLE (RW612)** | 10-minute run of the **current** firmware (BLE off) logging `heap=` / `heap_min=` (log line `main_mp2.c:540`), then the BLE build, same duration, same Wi-Fi. Also the boot lines: `heap: before tasks`, `boot: ... heap_free`, `heap: after lcd task`, new `heap: after bt_enable`, `heap: after scan start`. | Record the numbers in `docs/04-testing/`. Pass: `heap_min` after BLE >= 8 KB **and** no allocation failure in 10 min (requirement to validate; the current margin is 7.6-8.1 KB with 60 KiB). |
| T5 | ESP32 heap and flash | `ESP.getFreeHeap()` and `ESP.getMinFreeHeap()` before/after `ble_init()` and in the 1 Hz `[st]` line; build size report with the real node B tree (LCD + DHT libs) | image fits the chosen partition with at least 20 % free; min free heap stays above a floor to be set after the first measurement. |
| T6 | Negative cases | wrong company ID, malformed length, repeated packet, own `node_id`, `seq` wrap, reboot of the sender (seq restart) | all dropped/counted except the valid new alert after a reboot (random seq start). A second board or a phone nRF Connect advertiser can inject packets. |
| T7 | Range / interference | 1 m and 5 m (target, to validate), AP on, a phone scanning nearby | reception rate per burst logged; no promise made. |

---

## 6. Risks and mitigations (within D5: Wi-Fi and BLE together is mandatory)

| ID | Risk | Evidence | Mitigations, in the order to try |
|---|---|---|---|
| R1 | **RW612 heap exhausted**: 60 KiB heap with 7.6-8.1 KB minimum already; BLE host/controller glue adds an unknown amount. Out-of-memory in the Wi-Fi driver is the failure mode that already hurts ("RW612 no se recupera de un ERR_RTE sostenido", ARQUITECTURA section 9). | section 1.4 | M1 (160 KiB heap, 840 KiB are free) before anything else; measure with T4; then M2 (minimal BLE feature set) and M3 (stack high-water trims). Never lower lwIP settings (M5). |
| R2 | **Priority and stack configuration clash**: `configMAX_PRIORITIES` 5 vs BLE tasks at priority 6-10 (EdgeFast uses the number as the FreeRTOS priority); Wi-Fi tasks at 3, tcpip 2, timer 4 today; time slicing is off in our config (comment in `main_mp2.c:951-953`), so a high-priority BLE task can starve others. | section 1.2 | Move to `configMAX_PRIORITIES` 10 and re-assign all our tasks explicitly (document in README "Priorities"); keep the safety-relevant sense task above Wi-Fi as now; reduce BLE task priorities where the config allows (RX 1, HCI TX 2); `configCHECK_FOR_STACK_OVERFLOW 2` and the priority dump `log_task_priorities()` during bring-up. |
| R3 | **Build integration of EdgeFast + Ethermind + PSA crypto + fwk_platform into the hand-assembled IDE project** (about 100 SDK components, `host_msd_fatfs` pulls USB host and FatFS in the example manifest, no `west` here). Largest schedule risk (F5 target is 2-dic-2026). | section 1.5 | Step 2 is a build-only milestone; if it stalls beyond a fixed time box, switch to the fallback base: new project from `coex_wifi_edgefast` and port our app on top (Wi-Fi via the example's own init instead of WPL, or add `edgefast_wifi`). Decide with Joshua at the time-box. |
| R4 | **Missed adverts**: the Wi-Fi coexistence scheduler takes radio time; a passive scan with 50 % window can miss a short burst; controller-level duplicate filtering (`BT_LE_SCAN_PASSIVE` preset, Arduino default) would hide repeated alerts from the same address. | `bluetooth.h:2229`, `BLEScan.h:134` | Use no duplicate filtering; burst of about 1 s with 30-60 ms interval (16+ events); raise the scan window toward the interval; ESP32 `esp_coex_preference_set(ESP_COEX_PREFER_BT)`; optional keepalive re-announce while an alert is active; **local alert path is never delayed by BLE** (queue, non-blocking). |
| R5 | **MQTT disturbance during BLE bursts** (Wi-Fi time stolen by BLE on a shared radio): T3 is exactly this measurement. | T3 | Short bursts only (no continuous advertising); lower the telemetry rate during a burst (`APP_TLM_PERIOD_MS` 200 -> 400 for 1.5 s, node-local, no contract change), only if T3 shows gaps; make telemetry skip rather than queue (already so: "MQTT is informative"). |
| R6 | **ESP32 flash/RAM and Wi-Fi power save**: +726 KB flash (does not fit the default partition); `WiFi.setSleep(false)` plus 8.5 dBm leaves BLE the least air time. | section 2.3-2.4 | `huge_app` partition (decision for Joshua, check the real flash size); NimBLE-Arduino only if flash is a problem; try `WIFI_PS_MIN_MODEM`; keep 8.5 dBm (it is a Wi-Fi-only setting). |
| R7 | **Dedupe vs reboot**: a rebooted sender restarts `seq` at 0 and the receiver's 16-slot table drops it as already seen. | `alert_cmd.h:ALERT_CMD_DEDUPE_SLOTS` | Random 16-bit `seq` start at boot (contract rule); with 16 slots the collision chance is about 16/65536 per reboot (calculation, not a test). |
| R8 | **Company ID 0xFFFF** is a testing value (secondary sources only) and adverts are unauthenticated and spoofable. | section 4.1 | Single `#define`; state it in the demo; no security claim. |
| R9 | **CPU2 firmware image not in flash** or wrong version/compression: BLE never comes up, and boot may stall in `bt_enable`. | `fwk_platform_ble.c`, `conn_fwloader/readme.txt` | Step 1 checks flash contents with a board; flashing instructions in `firmware/rw612-node/README.md`; the BLE task times out and the node keeps running Wi-Fi/MQTT/local alerts (BLE failure must not stop the node). |
| R10 | Other sessions are editing `firmware/rw612-node/` and `firmware/esp32-node/` (node B LCD, node A LCD): merge conflicts in `main_mp2.c` and `esp32-node.ino`. | git log | Keep BLE in new files; the hooks in the existing files are 3-5 lines each; implement after those sessions commit. |

The five largest, for the summary: R1, R2, R3, R4/R5 (radio sharing), R6.

---

## 7. Implementation order

Each step builds on its own and can be tested alone. "Board" = needs a physical board (tell Joshua before).

| Step | Content | Board? | Test |
|---|---|---|---|
| 0 | **Contract**: `interfaces/ble-adv.md` (renamed), `v2v_protocol.h` (flag, constants, version 0.2), `mqtt-topics.md`/schema (`ble_rx`, `ble_tx`), `sync_protocol.py`, ARQUITECTURA/notes, ADR-0006 follow-up. | no | CI sync check passes |
| 1 | **Pure logic** `firmware/common/v2v_adv` + `alert_cmd`-style BLE dedupe wrapper + `lcd_text` source argument, with unit tests; copy to the ESP32 via sync. | no | `make -C tests/unit` |
| 2 | **RW612 build-only**: import BLE components, config headers, `FreeRTOSConfig.h` (priorities 10, heap 160 KiB), re-map task priorities; app unchanged (no BLE calls). Output: `.map` shows `ucHeap` size and free SRAM. | no (build) | headless build 0/0; **then flash and run the current firmware** to confirm Wi-Fi/MQTT unchanged (see step 3 for the board) |
| 2b | Regression on the board: 10 min Wi-Fi/MQTT with the new FreeRTOS config and no BLE (baseline T3/T4 numbers). Also read flash at 0x08400000/0x08540000. | **yes (A)** | `heap_min`, 0 gaps |
| 3 | **RW612 BLE up, no feature**: flash `rw61x_sb_ble_a2.bin` at 0x08540000 (one time); task `v2v_ble` calls `bt_enable`, logs heap lines, starts the passive scan and logs every manufacturer-data packet it sees (a phone with nRF Connect can generate packets). No TX yet. | **yes (A)** | `heap_min` with BLE running; Wi-Fi unaffected for 10 min |
| 4 | **RW612 TX**: burst on local alert/clear (`bt_le_adv_start` with `BT_LE_ADV_PARAM(...)`, `bt_le_adv_stop` after 1 s) + RX decode, dedupe in sense task, `alert_actuation_remote`, logs, counters, LCD text, telemetry fields. Sniffed with a phone (nRF Connect) before node B exists. | **yes (A)** (+ a phone) | phone sees the packet; self-test loop |
| 5 | **ESP32 flash/partition check and BLE size**: confirm the real board's flash size, choose the partition scheme; add `node_ble` with `BLE_ENABLE` (adv + scan + callback, no alert hookup). | **yes (B)** | boots, free heap logged, Wi-Fi/MQTT still stable 3 min |
| 6 | **ESP32 alert hookup**: `ble_tx` in `raise_alert`, `ble_poll` -> `io_remote_alert/clear`, dedupe, counters, `[st]` fields, telemetry fields. | **yes (B)** | B -> phone, phone -> B |
| 7 | **Two nodes together**: T1, T1b, T1c, T2 | **yes (A + B)** | section 5 |
| 8 | **Soak and close**: T3, T4, T5, T6, T7; update `docs/ARQUITECTURA.md` section 8 (F5) and `docs/project-notes.md`; evidence under `docs/04-testing/evidence/f5-.../`. | **yes (A + B + Pi)** | section 5 |

Steps 0, 1 and 2 (build part) need no board. Steps 2b-8 do (7 of 9). Rough size (ASSUMPTION): 0 and 1: 0.5 day; 2: 0.5-1 day, with R3 the unknown; 3-4: 1 day; 5-6: 0.5 day; 7-8: 1 day with Joshua at the bench.

---

## 8. Open questions for Joshua (all answered, see section 9)

1. **ESP32 partition:** approve switching node B to `huge_app` (3 MB app, no OTA, no change to the NVS used by `Preferences`), or ask for a NimBLE-Arduino measurement first? What is the real flash size of the node B dev kit?
2. **RW612 base:** keep `wifi_mqtt` and add the BLE components (recommended), or restart from `coex_wifi_edgefast`? Time box for the build integration (R3).
3. **BLE controller image:** OK to flash `rw61x_sb_ble_a2.bin` at 0x08540000 by hand on node A (non-monolithic, matches how the Wi-Fi image is handled today)?
4. **Company ID `0xFFFF`** acceptable for the class demo, given the sources are secondary?
5. **Clear packet:** use the new `V2V_FLAG_CLEAR` bit (recommended) or leave "alert ends by timeout (3 s)" and send no clear?
6. **Remove `v2v_node_info_t`** (GATT NodeInfo, unused) from the header now, or leave it?
7. **BLE headers in `board/`** (my reading of golden rule 6), or allow them in `drivers/`?
8. **Task priorities:** OK to change `configMAX_PRIORITIES` from 5 to 10 and re-map priorities in the RW612 firmware (touches every task)?
9. **Timing of implementation:** the other sessions are editing the same `main_mp2.c` and `esp32-node.ino`; start after they commit?

---

## 9. Decisions of 2026-12-01 (Joshua) and status

None of these changes ADR-0006, so no new ADR; they are summarised as D6 in `docs/ARQUITECTURA.md` section 6 and dated in `docs/project-notes.md`.

| # | Decision | Effect on this plan |
|---|---|---|
| 1 | ESP32: `huge_app` partition approved **if the board has 4 MB flash**. Read it with `esptool flash_id` when Joshua connects node B and report it. Built-in BLE (Bluedroid); NimBLE-Arduino only if built-in fails on size, RAM or coexistence. | Sections 2.2/2.3 stand. Step 5 starts with `flash_id`. |
| 2 | Node A keeps the `wifi_mqtt` base and adds EdgeFast BLE. **Time box: 3 hours of integration work.** If by then it does not build and advertise/scan with Wi-Fi up, stop and report; fallback is porting our app onto `coex_wifi_edgefast`. | R3 time box fixed. |
| 3 | Flashing `rw61x_sb_ble_a2.bin` at `0x08540000` by hand, once per board, like the Wi-Fi firmware. Source: `conn_fwloader/readme.txt` steps 2-4 and `coex_wifi_edgefast/example_board_readme.md` ("Flash Binaries"). | Steps go in `firmware/rw612-node/README.md` when step 3 is implemented. |
| 4 | Company ID `0xFFFF` for the demo, documented as ASSUMPTION (test / internal-use value, official SIG source not consulted). | Stated in `interfaces/ble-adv.md` and in `v2v_protocol.h`. |
| 5 | Add `V2V_FLAG_CLEAR`. Do not remove `v2v_node_info_t` now. | Done in the header; NodeInfo left, documented as unused. |
| 6 | BLE stack calls go in `services/` (as lwIP is used in `services/tlm_mqtt.c`). `fsl_*` includes only in `board/`. | **Supersedes the `board/` row of the section 3.1 table**: `services/v2v_ble.c` includes the EdgeFast headers (`<bluetooth/*.h>`); `board/` keeps only what needs `fsl_*` (controller power/reset glue, if any). |
| 7 | `configMAX_PRIORITIES` 5 -> 10. Keep our relative order (sense > tlm > lcd), give EdgeFast the priorities it expects. | Step 2. |
| 8 | Random initial `seq` after boot; `configTOTAL_HEAP_SIZE` 160 KiB, then tune with `heap_min`. | Contract rule; step 2. |

### Order of work

- **Done:** step 0 (contract) and step 1 (pure logic).
- **ESP32 integration (steps 5-6):** after the node B session commits its HC-SR04 timeout fix (watch `git log`).
- **RW612 integration (steps 2-4):** after the RW612 bench session commits its calibration (the commit that closes OPEN-014).
- Commit and push after each step that builds clean (explicit paths, conventional message, no attribution lines, `hcsr04.c` out). Joshua is told before every step that needs a board.

### Step status

| Step | Status |
|---|---|
| 0 Contract | **Done 2026-12-01.** `interfaces/ble-adv.md` (renamed from `ble-gatt.md`), `v2v_protocol.h` v0.2 (`V2V_FLAG_CLEAR`, `V2V_BLE_*`), MQTT contract v0.5 (`ble_rx`, `ble_tx`, schema), `sync_protocol.py`, ARQUITECTURA D6, ADR-0006 follow-up. |
| 1 Pure logic | **Done 2026-12-01.** `firmware/common/{include,src}/v2v_adv.*` + `tests/unit/test_v2v_adv.c` (27 tests); all 7 unit test programs pass (zig cc, `-Wall -Wextra -Werror -pedantic`); integration tests 178 passed. Left for the firmware steps, to avoid files other sessions own: the `lcd_text` "source" argument and the `ble_rx`/`ble_tx` fields in `tlm_json`. |
| 5 (ESP32 flash) | **Done 2026-12-01 (read only).** `esptool flash-id` on node B: 4 MB, condition of decision 1 met. Correction to section 2.3: a sketch-folder `partitions.csv` does **not** lift the build's size check (limit comes from the board menu), so the partition scheme is selected with `--board-options PartitionScheme=huge_app` / the IDE menu (documented in `firmware/esp32-node/README.md`). |
| 5-6 (ESP32 code) | **Written, builds, not bench-tested.** `node_ble.{h,cpp}` (commit `8573b5e`) and the hooks in `esp32-node.ino` (TX on local alert start/end, RX through `io_remote_alert/clear`, `[st]` counters, `ble_rx`/`ble_tx` in telemetry). Builds: 1,055,879 B with `BLE_ENABLE 0`; 1,784,826 B (56 % of 3 MB) with `BLE_ENABLE 1` + `huge_app`. Two library behaviours to confirm on the bench: advertising starts from `setAdvertisementData()` through the GAP event handler (core 3.3.8), and the scan callback with `wantDuplicates=true` does not grow the heap. |
| 5-6 full build | **Done 2026-12-01.** Real libraries (user sketchbook: DHT 1.4.7, Unified Sensor 1.1.15, hd44780 1.3.2), `LCD_ENABLE 1`, `huge_app`: `BLE_ENABLE 0` 1,118,095 B flash / 50,132 B RAM; `BLE_ENABLE 1` **1,859,354 B (59 % of 3 MB) / 66,160 B (20 %)**. Not flashed: node B is bench-tested first by its own session with `BLE_ENABLE 0`, then the BLE bench. |
| 2-4, 7-8 | Not started (RW612 waits for the commit closing OPEN-014; 7-8 need both nodes). |
