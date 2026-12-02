# Diagramas (MP2 y F5)

| Archivo | Qué muestra |
|---|---|
| `rw612_conexiones.png/.svg` | Cableado del nodo A (FRDM-RW612), valores de `hardware/pinout.md` (DEC-005, DEC-011); LCD 16x2 + PCF8574T en FC2 (J2-18/J2-20) |
| `esp32_conexiones.png/.svg` | Cableado del nodo B (ESP32 DevKitC): pot de freno en GPIO32, LEDs 25/26/27, buzzer pasivo en GPIO33; propuesto: ultrasónico GPIO18/19, DHT11 GPIO4, pot TPS GPIO34, LCD 16x2 + PCF8574T en GPIO21/22 |
| `sistema_mp2.png/.svg` | Arquitectura MP2: nodos → Wi-Fi → Raspberry Pi 5 (Mosquitto) → dashboard Node-RED; BLE V2V como fase F5 |
| `sistema_f5.png/.svg` | Arquitectura F5: sensores, LCD y modelo de velocidad (TPS + freno) en cada nodo, MQTT a Mosquitto en la Pi (modo pit, V2V-PIT, ACL), dashboard Python con vista de pista y comandos, BLE V2V por advertising (ADR-0006, en implementación) |
| `flujo_mqtt.png/.svg` | Topics `v2v/{node_id}/telemetry|alert|status` con QoS, retain y LWT |

El LCD (interfaz PCF8574T de 4 pines + cable aparte de 5 V al pin 2 del LCD) se dibuja igual en los dos nodos con `tools/diagrams/lcd.py`; alimentación verificada en banco el 2026-12-01.

Voltajes de los divisores: calculados, no medidos (salvo la calibración del freno del ESP32, medida en banco).

## Regenerar (PowerShell, desde la raíz del repo)

```powershell
python -m venv tools/diagrams/.venv
tools/diagrams/.venv/Scripts/pip install -r tools/diagrams/requirements.txt
Set-Location tools/diagrams
foreach ($s in "rw612.py","esp32.py","sistema.py","sistema_f5.py","flujo.py") { .venv/Scripts/python $s }
Move-Item *.png, *.svg ../../docs/diagrams/ -Force
Set-Location ../..
```
