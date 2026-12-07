# Capturas del dashboard en modo reproducción (línea C, datos del 2026-12-03)

**Son reproducciones de datos grabados el 2026-12-03, no capturas en vivo.** Cada PNG es la ventana completa
del dashboard real (`dashboard/fan-pid/fan_dashboard.py`) alimentada con un CSV grabado ese día mediante
`--replay`: las líneas `[fan] d` del CSV y los eventos (`.log` del banco o `.txt` del dashboard) entran por el
mismo camino que el puerto serie, así que indicadores, gráficas, sombreado del supervisor, marcas de eventos y
tabla de métricas los calcula el mismo código que en vivo. En cada captura se ve la etiqueta roja
"Reproducción: &lt;archivo&gt; ×máx", el título "REPRODUCCIÓN de …", los controles deshabilitados y "en pausa"
(la reproducción se detiene en el instante de la captura). No se abrió ningún puerto serie ni se envió ningún
comando.

- Eje x: reloj del nodo (`t_ms / 1000`), el mismo tiempo que la columna `t_ms` de los CSV.
- Ventana de gráficas: 30 s, terminando en el tiempo de la captura. Banda de `t_s`: 5 % (valor por defecto).
- La columna "Hora" de la tabla de métricas es la hora de la laptop **al grabar** (`t_pc` del CSV), no la de la
  reproducción.
- Ganancias: `presentacion_kp9` y `E4_steps_r40_70` las traen en sus eventos (`# start … gains=(1.23, 1.47, 0.0)`
  y `[fan] ev gains kp=1.230 …`). `E4_open_p_tps_brake` y `E4_auto_tps_brake` se grabaron después de
  `E4_steps_r40_70` sin reinicio del nodo (t_ms continuo), con Kp 1.23 / Ti 1.47 / Td 0 todavía vigentes;
  `E5L1`, `E5L3` y `E5L3b` son tras reflashear (t_ms reinicia) con los valores de firmware `FAN_KP 1.23`,
  `FAN_TI_S 1.47`, `FAN_TD_S 0` (los mismos que imprime el arranque en `E2b_boot.log`). Para esos cinco se
  pasó `--gains 1.23,1.47,0`.
- Ventana a 1920×1080 maximizada (la captura queda de 1920×1020: la barra de tareas no entra).

## Capturas

| Captura | Archivo fuente | Tiempo (reloj del nodo) | Qué se ve | Métricas relevantes |
|---|---|---|---|---|
| `01_simc_escalones.png` | `../E4_steps_r40_70.csv` + `.log` | ventana 255.9–285.9 s | Modo `r`, PI SIMC (Kp 1.23, Ti 1.47 s, Td 0). Tres escalones: 70→40 (256.2 s), 40→70 (266.4 s), 70→40 (276.45 s). `u` sin saturar | Tabla (4 escalones hasta ese momento): 40→70: t_r 1.42 s, t_s 2.25 s, M_p 3.3 %, e_ss −0.40, u máx 88.1; 70→40: 1.63 / 2.35 / 3.5 / −0.02 / 41.1; 40→70: 1.47 / 2.35 / 3.3 / −0.06 / 86.8; 70→40: 1.57 / 2.30 / 4.5 / −0.00 / 41.1 |
| `02_sin_control_p.png` | `../E4_open_p_tps_brake.csv` + `.log` | ventana 491–521 s | Modo `p` (sin control: duty = referencia del pot): TPS bajo, luego al máximo (503–507 s). `u` = `ref` | Sin tabla (lazo abierto, la tabla solo mide modos `a`/`r`). Error medio r − y: +4.7 pp con TPS bajo (497–502.5 s: ref 28.2 %, y 23.5 %, zona muerta del ventilador) y +1.2 pp con TPS alto (510–521 s) |
| `03_con_control_a.png` | `../E4_auto_tps_brake.csv` + `.log` | ventana 415–445 s | Modo `a` (PI) con la misma maniobra de TPS: TPS bajo y luego al máximo (426–429 s). `u` se separa de `ref` para corregir; satura a 100 % en la subida | Error medio r − y: +0.17 pp con TPS bajo (421–425.5 s: ref 27.1 %, y 26.9 %) y +0.02 pp con TPS alto (433–445 s). La tabla muestra 2 "escalones" detectados en las rampas del pot (no son escalones limpios) |
| `04_kp9_cambio.png` | `../presentacion/presentacion_kp9.csv` + `.txt` | ventana 360–390 s (datos desde 367.3 s) | Cambio Kp 1.23 → 9 (marca morada en 383.60 s; "Kp 9.000" en indicadores y campos). Con Kp 9 `u` empieza a brincar 70–100 % aunque y ≈ ref. Después: freno local (alerta 386.50 s, HOLD sombreado naranja) y clear (388.55 s) | Antes del cambio (376–383.5 s) `u` 34.5–100 %; entre el cambio y la alerta (383.6–386.45 s) `u` 0–100 %. Tabla igual a la del dashboard en vivo (ver abajo) |
| `05_kp9_oscilacion.png` | `../presentacion/presentacion_kp9.csv` + `.txt` | ventana 376.95–406.95 s (fin de la grabación) | Con Kp 9, al volver de HOLD la referencia queda en 62.7 % y `y` oscila alrededor: 392–397 s `y` 36.7–71.4 % y `u` brinca entre 0 y 100 % (18 muestras en 0 %, 29 en 100 %); 397–402 s la oscilación se amortigua (`y` 57.9–64.7 %, `u` 35–97 %); al final `y` baja a 55.7 % y `u` vuelve a 100 % | Tabla al final: 36.7→27.4 en curso, e_ss 1.55, u máx 100 sat; 87.2→96.0 t_r 3.28 no asentó; 51.0→56.3 M_p 534.8 (rampa, no escalón); 69.1→64.1; 82.9→96.3 t_r 2.47. Coincide fila por fila con la tabla que el dashboard guardó en vivo en `presentacion_kp9.txt` |
| `06_frenado_h.png` | `../E5L1_r80_h3000.csv` + `.log` | ventana 4–34 s (datos desde 13.1 s) | Modo `r 80` (marca gris de cambio de modo en 13.5 s), luego `h 3000` (alerta serial en 23.45 s, marca roja). BRAKE (rojo) 23.45–24.65 s: ref 80 → 30 %; HOLD (naranja) hasta 26.45 s; RECOVER (amarillo) 30 → 80 % hasta 28.95 s; NORMAL | `y` mínima 32.6 %, `u` 15.1–84.3 % durante el frenado. Tabla: 27.8→80.0 t_r 2.02 s, M_p 1.8 %, e_ss 0.97, u máx 100 sat; su t_s 17.60 s no es el del escalón: la ventana de la métrica llega hasta el frenado (la rampa del supervisor no cuenta como escalón nuevo) |
| `07_frenado_local.png` | `../E5L3_auto_local_brake.csv` + `.log` | ventana 119.9–149.9 s | Modo `a`, pot de freno del nodo B: dos alertas locales (`src=local`, 137.20 s y 141.05 s), HOLD sombreado naranja 137.25–139.30 s y 141.10–143.15 s, clear (marcas verdes) 2.05 s después de cada alerta. El freno se pisó con el TPS bajo, así que `ref_drv` ya estaba cerca del nivel de 30 % | Durante HOLD ref ≈ 25.7–27 % (el pot ya bajaba la referencia por debajo del nivel). La tercera alerta (150.05 s) cae al final de la grabación, fuera de la ventana. Tabla: escalones detectados en las rampas del pot (no limpios) |
| `08_frenado_local_sostenido.png` | `../E5L3b_auto_local_brake_short.csv` + `.log` | ventana 178.5–208.5 s (datos desde 188.55 s) | Modo `a`, TPS al máximo, pisada corta del pot de freno del nodo B (94–96 %, soltado en ≈ 200.6 s). Alerta local (`src=local`, marca roja en 199.75 s), BRAKE 199.80 s, HOLD (naranja) 199.85–201.85 s, clear (marca verde) 201.80 s, RECOVER (amarillo) 201.85–205.25 s, NORMAL. Al soltar el pedal `ref_drv` (gris discontinua) vuelve a ≈ 98 % pero `ref` se queda en 30 %: es el supervisor, no el pot, el que sostiene la velocidad baja; luego sube a 20 %/s | `y` 95.6 → 40.0 % (mínimo en 202.85 s) → ≈ 95 %; `u` 0 % durante HOLD, 100 % al final de RECOVER. El hard_brake local dura 2.05 s (clear antes de los 3 s de `hold_ms`). Tabla: una fila (37.4 → 28.1 en curso, la caída de `ref` al entrar en BRAKE) |

## Presentación (Kp = 9)

`../presentacion/presentacion_kp9.csv` / `.txt` son copias de `dashboard/fan-pid/captures/2026-12-03_203231_prueba.csv`
/ `.txt` (`captures/` está en `.gitignore`). **La grabación de la presentación solo duró 40 s (nodo 367.3–406.95 s,
20:32:31–20:33:11) y solo incluye el cambio a Kp = 9**: los cambios de ganancias anteriores y la vuelta a SIMC no
quedaron grabados. La tabla de métricas del `.txt` tiene además filas de antes de grabar (20:28) que no están en
el CSV.

Alineación de eventos: el `t=` del `.txt` **no** es el reloj del nodo sino el tiempo del dashboard, que empieza en
la primera línea de datos que recibió (nodo 11.20 s). La alerta local escrita como `t=375.30 s` es el nodo
386.50 s, la primera muestra con `sup` ≠ 0 en el CSV (`sup=1` en 386.50 s, `sup=2` desde 386.55 s); el clear
(`t=377.35 s`) es el nodo 388.55 s, donde `sup` vuelve a 0; Kp 9 se aplicó en el nodo 383.60 s. Las dos fuentes
eran correctas, con bases de tiempo distintas: base = 11.20 s, comprobada con las horas de la laptop
(20:32:50.987 en el `.txt` frente a 20:32:50.897 de la fila `sup=1` en `t_pc`; la hora sola da 11.30 ± 0.2 s) y
con las dos transiciones del supervisor (alerta y clear) que caen exactamente en la muestra. Lo calcula
`fan_replay.align_txt()` y lo comprueba `test_fan_replay.py::test_presentation_capture_alignment`.

## Cómo se generaron

```powershell
$E = "docs/04-testing/evidence/fan-pid-2026-12-03"; $O = "$E/dashboard_replay"
$P = "dashboard/fan-pid/fan_dashboard.py"; $S = "--speed","0","--snap-window","30","--snap-exit","--snap-dir",$O
python $P --replay $E/E4_steps_r40_70.csv @S --snap-at 285.9 --snap-names 01_simc_escalones
python $P --replay $E/E4_open_p_tps_brake.csv --gains 1.23,1.47,0 @S --snap-at 521 --snap-names 02_sin_control_p
python $P --replay $E/E4_auto_tps_brake.csv --gains 1.23,1.47,0 @S --snap-at 445 --snap-names 03_con_control_a
python $P --replay $E/presentacion/presentacion_kp9.csv @S --snap-at 390,406.95 --snap-names 04_kp9_cambio,05_kp9_oscilacion
python $P --replay $E/E5L1_r80_h3000.csv --gains 1.23,1.47,0 @S --snap-at 34 --snap-names 06_frenado_h
python $P --replay $E/E5L3_auto_local_brake.csv --gains 1.23,1.47,0 @S --snap-at 149.9 --snap-names 07_frenado_local
python $P --replay $E/E5L3b_auto_local_brake_short.csv --gains 1.23,1.47,0 @S --snap-at 208.5 --snap-names 08_frenado_local_sostenido
```

Los eventos se toman del archivo con el mismo nombre (`.log` o `.txt`). `--speed 0` llega al instante pedido
sin esperar (el estado del dashboard depende solo de los datos, no del ritmo); para verlo a tiempo real se usa
`--speed 1` y los controles "⏸ Pausa" / "Ir a t" de la barra superior. Mientras corre, la ventana está siempre
encima: no moverla ni taparla.
