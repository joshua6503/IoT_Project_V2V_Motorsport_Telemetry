# V2V Motorsport Telemetry

## Control Theory line (this branch)

This branch (`feat/control-fan-pid`, tag `teoria-presentacion-2026-12-03`) is the **Control Theory** version
(line C): a PI fan speed loop on **node B** (ESP32) with a cooperative-brake supervisor, watched from a laptop
dashboard over the **serial port** (no MQTT). It is local to node B and is not merged into `main`.

- **Wiring:** fan PWM on GPIO16 through a 2N2222 (open collector), tachometer on GPIO35 with a 10 kΩ pull-up
  and 10 nF, fan on its own 12 V supply with common GND. Details: [`hardware/pinout.md`](hardware/pinout.md).
- **Build:** copy `config.example.h` to `config.h` (see Getting started below), set `#define APP_ENABLE_FAN_PID 1`,
  select *Huge APP* and upload node B as in [`firmware/esp32-node/README.md`](firmware/esp32-node/README.md).
  Logic: `firmware/common/src/fan_ctrl.c`; node code: `firmware/esp32-node/esp32-node/node_fan.cpp`.
- **Dashboard:** close the Arduino Serial Monitor first, then:

  ```powershell
  Set-ExecutionPolicy -Scope Process Bypass        # only if PowerShell blocks the script
  .\dashboard\fan-pid\start-fan-dashboard.ps1      # auto-detects the port; -Port COMx or -Sim (no hardware)
  ```

  Details: [`dashboard/fan-pid/README.md`](dashboard/fan-pid/README.md).
- **Bench evidence:** [`docs/04-testing/evidence/fan-pid-2026-12-03/`](docs/04-testing/evidence/fan-pid-2026-12-03/).

Switching back to `main` requires re-flashing node B (see [Branches](#branches)).

**Telemetry and safety platform for connected competition vehicles (Formula Student, karting, Baja SAE): edge-detected hazards shared vehicle-to-vehicle over BLE, live telemetry over Wi-Fi/MQTT.**

[![CI](https://github.com/joshua6503/IoT_Project_V2V_Motorsport_Telemetry/actions/workflows/ci.yml/badge.svg)](https://github.com/joshua6503/IoT_Project_V2V_Motorsport_Telemetry/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

> **Status (see [`docs/ARQUITECTURA.md`](docs/ARQUITECTURA.md) §8):** MP2 delivered on 2026-11-25: both nodes
> publish over Wi-Fi/MQTT to Mosquitto on the Raspberry Pi 5 (pit mode, ACL) and the Python dashboard shows
> them and sends commands. **F5 in progress:** simulated speed and track, LCD on the nodes, node B sensors and
> V2V over BLE advertising with Wi-Fi + BLE at the same time on the RW612. V2V alerts work both ways over BLE on
> the bench (2026-12-02); node A MQTT publish errors with BLE on are still open.

## The problem

In student and amateur motorsport, a driver has no idea that the car ahead just
braked hard behind a crest, that there is an obstacle on the racing line, or that
a car is overheating. Teams also rarely have an affordable way to see live
telemetry and keep a history.

## The solution

Each vehicle is a node that:

1. **measures and publishes** its telemetry (IoT plane: Wi-Fi + MQTT to the dashboard), and
2. **detects critical events at the edge** (hard braking, obstacle, over-temperature)
   and **shares them with the other vehicles over BLE advertising** (V2V plane, ADR-0006). The
   receiving vehicle drives an actuator (LED, buzzer).

The safety path is local/BLE; MQTT is informative. No alert depends on the broker.

## Architecture

```mermaid
flowchart LR
    subgraph N["Vehicle nodes"]
        A["Node A · rw612-a<br/>FRDM-RW612<br/>FreeRTOS + lwIP + EdgeFast BLE"]
        B["Node B · esp32-b<br/>ESP32 classic<br/>Arduino"]
    end
    BLE{{"BLE advertising (broadcast)<br/>V2V plane, no GATT"}}
    subgraph PI["Raspberry Pi 5 (gateway)"]
        MQ[("Mosquitto<br/>user/password + ACL")]
        MODE["home: Wi-Fi client<br/>pit: AP V2V-PIT, 10.42.0.1"]
    end
    subgraph L["Team laptop"]
        DASH["Python dashboard<br/>Tkinter + paho-mqtt (DEC-015)"]
    end
    A <--> BLE <--> B
    A -- "Wi-Fi/MQTT telemetry, alert, status" --> MQ
    B -- "Wi-Fi/MQTT telemetry, alert, status" --> MQ
    MQ --> DASH
    DASH -- "cmd (DEC-013)" --> MQ
```

- **Node A** (`firmware/rw612-node`): NXP FRDM-RW612, MCUXpresso, FreeRTOS + lwIP on the SDK
  `wifi_examples/wifi_mqtt` base (DEC-012), EdgeFast BLE next to Wi-Fi, LCD 16x2 over I2C.
- **Node B** (`firmware/esp32-node`): ESP32 classic, Arduino IDE, built-in BLE (Bluedroid), LCD 16x2 over I2C.
- **Gateway** (`gateway/pi`): Raspberry Pi 5 with Mosquitto (users and ACL, ADR-0003). Two network modes
  because its Wi-Fi radio cannot be client and AP at once: **home** (client of the home Wi-Fi, maintenance)
  and **pit** (AP `V2V-PIT`, broker at `10.42.0.1:1883`, work with the nodes and demo). The nodes always
  point to `V2V-PIT`.
- **Dashboard** (`dashboard/python`): Python (Tkinter + matplotlib + paho-mqtt) on the team laptop (DEC-015).
  Shows both nodes, gauges, 5-min charts, the track, the alert log, and sends `cmd` commands. This is the
  dashboard presented at NXP.
- **Node-RED** (`dashboard/node-red`): kept, not maintained (not updated for F5, not presented).

Contracts: [`interfaces/`](interfaces/). Current decisions: [`docs/ARQUITECTURA.md`](docs/ARQUITECTURA.md) §6
(Spanish) and the ADRs in [`docs/adr/`](docs/adr/).

## Hardware

| Role | Board | Notes |
|---|---|---|
| Node A | NXP **FRDM-RW612** (Arm Cortex-M33, Wi-Fi 6, BLE 5.4, 802.15.4) | MCUXpresso IDE + SDK |
| Node B | **ESP32** classic, 4 MB flash (dev-kit model TBD) | Arduino IDE |
| Gateway | **Raspberry Pi 5** | Mosquitto, home/pit modes |
| Dashboard | Team laptop (Windows) | Python |
| Sensors / actuators | HC-SR04, DHT11, brake pot, TPS pot; LEDs, buzzer; LCD 16x2 with PCF8574T I2C backpack | pins in [`hardware/pinout.md`](hardware/pinout.md), BOM in [`hardware/bom.md`](hardware/bom.md) |

## Getting started

### Prerequisites

| Tool | Version | For |
|---|---|---|
| Git | any recent | clone |
| MCUXpresso IDE | 25.6.136 | node A |
| MCUXpresso SDK for FRDM-RW612 | 26.06.00 | node A |
| Arduino IDE with the **esp32 by Espressif Systems** core | 3.3.x (tested 3.3.8) | node B |
| Python | 3.12 | dashboard, simulator, tests |

**The NXP SDK is not in the repo** (it is never committed). Install it from NXP and import it into
MCUXpresso IDE before building node A.

### 1. Clone

```powershell
git clone https://github.com/joshua6503/IoT_Project_V2V_Motorsport_Telemetry.git
cd IoT_Project_V2V_Motorsport_Telemetry
```

### 2. Secrets

Wi-Fi and MQTT credentials live in git-ignored headers. Copy each template and fill it in:

```powershell
Copy-Item firmware/esp32-node/esp32-node/config.example.h firmware/esp32-node/esp32-node/config.h
Copy-Item firmware/rw612-node/app/net_config.example.h firmware/rw612-node/app/net_config.h
```

Never commit `config.h` or `net_config.h`.

### 3. Each part

| Part | Short step | Full guide |
|---|---|---|
| Gateway | Set up the Pi once in home mode, then switch to pit mode | [`gateway/pi/README.md`](gateway/pi/README.md) |
| Node A | Import the SDK example into MCUXpresso, add the repo layers, build and flash | [`firmware/rw612-node/README.md`](firmware/rw612-node/README.md) |
| Node B | Run `python tools/sync_protocol.py`, open the sketch, select *ESP32 Dev Module* and the *Huge APP* partition, upload | [`firmware/esp32-node/README.md`](firmware/esp32-node/README.md) |
| Dashboard | Create the `.venv`, install `requirements.txt`, run `dashboard.py` | [`dashboard/python/README.md`](dashboard/python/README.md) |

Without hardware, the simulator publishes both nodes: [`tools/node-simulator/README.md`](tools/node-simulator/README.md).

### 4. Tests

```powershell
make -C tests/unit                         # needs host gcc
pip install -r tests/integration/requirements.txt
pytest tests/integration -v
```

## Branches

| Branch | What |
|---|---|
| `main` | The IoT V2V project (this README). |
| `feat/control-fan-pid` | Control Theory version: fan PID on node B with a serial dashboard. Tagged `teoria-presentacion-2026-12-03`. It is **not merged into `main`**. |

Switch branches:

```powershell
git switch feat/control-fan-pid   # Control Theory line
git switch main                   # IoT V2V project
```

The node B firmware differs between the two branches. **Re-flash node B after every branch switch.**

## Repository layout

```
interfaces/     protocol contracts, source of truth (MQTT topics, JSON Schema, BLE advertising, C header)
firmware/
  common/       pure C logic, unit-tested on the host
  rw612-node/   FRDM-RW612 firmware: app / services / drivers / board
  esp32-node/   ESP32 Arduino sketch
gateway/
  pi/           Raspberry Pi 5: Mosquitto, home/pit modes, ACL
  docker-compose.yml   local broker for development on a laptop
dashboard/
  python/       Python dashboard (presented)
  node-red/     Node-RED flows (kept, not maintained)
tools/          sync_protocol.py, node-simulator
tests/          unit (Unity) · integration (pytest) · hil (checklist)
hardware/       pinout and BOM
docs/           ARQUITECTURA.md, ADRs, test evidence, school deliverables, project notes
```

## Tech stack

C99 · MCUXpresso SDK · FreeRTOS · lwIP · EdgeFast BLE · Arduino-ESP32 · BLE advertising ·
MQTT (Eclipse Mosquitto 2) · Raspberry Pi OS · Python 3.12 (Tkinter, matplotlib, paho-mqtt, pytest, jsonschema) ·
Unity · GitHub Actions · Mermaid

## Team

- Joshua Alejandro Chávez Montero
- Mario Alberto Mireles González
- Kevin Rincones Partida
- Jair Santana Renteria

## License

[MIT](LICENSE)
