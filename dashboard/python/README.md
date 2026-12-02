# Dashboard Python (MP2)

Dashboard de escritorio (Tkinter + matplotlib + paho-mqtt) para MP2: muestra los dos nodos y envía
comandos. Es el dashboard de MP2 (DEC-015); el de Node-RED sigue en `dashboard/node-red/` para la
presentación en NXP.

## Instalación

Desde la raíz del repo, en PowerShell, con el `.venv` del proyecto (sin instalar nada global):

```powershell
.venv\Scripts\Activate.ps1
pip install -r dashboard/python/requirements.txt
```

## Ejecución

```powershell
.venv\Scripts\python dashboard/python/dashboard.py
```

Pide la contraseña del usuario MQTT con entrada oculta. Nunca se guarda en un archivo.

| Opción | Variable de entorno | Por defecto |
|---|---|---|
| `--broker host[:puerto]` | `V2V_BROKER` | `192.168.0.239:1883` (la Pi en la red de casa; en modo pit usa `10.42.0.1:1883`) |
| `--username` | `V2V_MQTT_USER` | `dashboard` |
| (sin opción) | `V2V_MQTT_PASSWORD` | pregunta con entrada oculta |
| `--nodes a,b` | | `rw612-a,esp32-b` |

```powershell
# ejemplo: modo pit
.venv\Scripts\python dashboard/python/dashboard.py --broker 10.42.0.1:1883
```

## Qué muestra cada panel

- **Estado de conexión** (arriba): verde si está conectado al broker; rojo si el broker lo rechaza o se cae
  (reintenta solo).
- **Banner rojo**: «ALERTA CRÍTICA — nodo / tipo» durante 3 s después de cada alerta crítica.
- **Una tarjeta por nodo** (`rw612-a`, `esp32-b`; aparece otra si llega un nodo nuevo):
  - *En línea / Fuera de línea*, según el estado retenido del nodo (LWT).
  - *Último mensaje*: hace cuántos segundos llegó algo del nodo.
  - Cinco indicadores circulares: *Velocidad* (km/h), *TPS* (%), *Freno* (%), *Temperatura* (°C) y
    *Distancia* (cm). Se alimentan de los topics `v2v/+/sensor/{speed_kmh|tps_pct|brake_pct|temp_c|distance_cm}`.
    Velocidad y TPS son de una sola franja azul (no tienen umbral de seguridad). Franjas verde/amarillo/rojo (umbrales por defecto
    del firmware, por calibrar, OPEN-005): freno 50/70 %, temperatura 30/35 °C, distancia 30/15 cm (invertida:
    cerca es rojo). Muestra «--» (o «sin eco» en distancia) si el valor es `null`, si el nodo no publica esa
    variable (`esp32-b` solo publica freno) o si el último dato tiene más de 5 s.
- **Pista** (pestaña por defecto, decisión D2): circuito cerrado de `TRACK_LENGTH_M` = 1000 m (PROPUESTO, se
  cambia en `track.py`) con línea de meta. Cada nodo es un punto del color de su tarjeta, siempre dentro de la
  banda de asfalto (cada nodo en su carril, a 1/3 y 2/3 del ancho con dos nodos), en la posición
  `odo_m mod longitud`, con su nombre, velocidad en km/h y vueltas completadas. Solo usa `odo_m` y `speed_kmh`
  del `telemetry`; **no integra la velocidad**: la verdad es siempre el último `odo_m` publicado y de él salen
  las vueltas. Para que se vea fluido, un bucle de ~30 fps solo mueve los items del canvas: el punto se dibuja en
  `último odo_m + velocidad x tiempo desde ese mensaje` y, al llegar un `odo_m` nuevo, se mezcla hacia él en
  ~300 ms (si el error pasa de 50 m, por ejemplo tras un reinicio o un hueco largo, salta). El punto nunca
  retrocede por una corrección: si el valor real queda atrás, avanza más lento hasta que lo alcanza. Un nodo
  sin mensajes por más de 2 s o fuera de línea se congela y se dibuja gris («sin señal»). Un nodo con alerta
  parpadea (borde rojo) 3 s. Si `odo_m` baja (el nodo se reinició) las vueltas vuelven a 0, el punto se
  reinicia y queda una fila en el registro. Un frenado brusco se ve como el punto que casi se detiene y la
  velocidad que cae. La lógica pura está en `track.py` (`tests/integration/test_track.py`).
- **Tarjetas con más de 2 nodos**: la columna de tarjetas tiene barra de desplazamiento (rueda del ratón); cada
  tarjeta conserva su tamaño legible. Con 2 nodos se ve igual que antes, sin barra.
- **Gráficas en vivo** (pestaña «Gráficas (5 min)») de los últimos 5 minutos, una por variable, con los dos nodos en la misma gráfica.
  Un `null` corta la línea. Se redibujan a ~2 Hz.
- **Registro**: una fila por alerta recibida (hora, nodo, tipo, severidad; en rojo las críticas) y por
  cada comando enviado (en azul, nodo `→ destino`). Guarda las últimas 200.
- **Comandos**:
  - *Destino*: `rw612-a`, `esp32-b` o `todos` (publica en `v2v/all/cmd`).
  - *Severidad*: `warning` (por defecto) o `critical`.
  - *Duración (ms)*: de 100 a 10000, por defecto 3000.
  - *Enviar alerta*: comando `alert` de tipo `manual`. *Apagar alerta*: comando `clear`.
- **Reenviar frenado brusco a los demás nodos** (DEC-014, apagado al iniciar): si un nodo X publica una alerta
  `hard_brake`, el dashboard envía `alert hard_brake critical` con `source_node=X` a los demás nodos. Es actuación
  remota por el broker, **no** el camino de seguridad; el V2V directo es BLE (F5).

El contrato de los comandos está en `interfaces/mqtt-topics.md`. Los nodos reales aún no reaccionan a los
comandos (falta el firmware); el simulador (`tools/node-simulator`) sí los registra en su log.

Las alertas, el estado y el último mensaje siguen saliendo de `v2v/+/alert`, `v2v/+/status` y `v2v/+/telemetry`.

La ventana mide 1340x690 (se reduce si la pantalla es más chica) para entrar en 1366x768.

## Prueba sin placas

```powershell
# terminal 1: nodos simulados (no pisan el estado de los reales)
.venv\Scripts\python tools/node-simulator/simulator.py --broker 192.168.0.239:1883 --username dashboard --nodes sim-01,sim-02
# terminal 2
.venv\Scripts\python dashboard/python/dashboard.py --nodes sim-01,sim-02
```

El simulador conduce cada nodo con un patrón de acelerador/freno (incluye frenados bruscos que además
publican `hard_brake`) y envía `tps_pct`, `speed_kmh` y `odo_m`. Para ver la pista sin alertas aleatorias
añade `--alert-prob 0`; con `--reboot-after 60` simula un reinicio de los nodos.
