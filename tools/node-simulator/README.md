# node-simulator

Fake nodes (default `rw612-a` and `esp32-b`) that publish schema-valid telemetry, per-variable
`sensor/{brake_pct|temp_c|distance_cm|tps_pct|speed_kmh}` topics (2 Hz), retained status with LWT, and alerts.
Each node follows a looping driving pattern (full throttle, partial throttle, a hard brake of ~55 km/h,
a gentle brake), so telemetry carries `tps_pct`, `brake_pct`, `speed_kmh` and `odo_m` (contract v0.4).
Every hard brake also publishes a `hard_brake`/`critical` alert. The second node runs the same pattern
17 s later. Speed model constants live in the simulator only. Lets the dashboard and integration tests run without hardware.

```powershell
python -m venv .venv
.venv\Scripts\Activate.ps1
pip install -r tools/node-simulator/requirements.txt

python tools/node-simulator/simulator.py --help
# credentials: env vars (preferred) or hidden prompt; never put the password in a file
$env:V2V_BROKER = "10.42.0.1:1883"      # pit mode; in home mode use RaspPi5.local
$env:V2V_MQTT_USER = "dashboard"        # any user the broker knows
python tools/node-simulator/simulator.py                     # asks the password (hidden)
```

| Option | Env var | Default | Meaning |
|---|---|---|---|
| `--broker` | `V2V_BROKER` | `localhost:1883` | `host[:port]` |
| `--username` | `V2V_MQTT_USER` | none | MQTT user (anonymous if unset) |
| `--password` | `V2V_MQTT_PASSWORD` | prompt | hidden prompt when a user is set |
| `--nodes` | | `rw612-a,esp32-b` | comma-separated node ids |
| `--node-id` | | | single node (overrides `--nodes`) |
| `--rate` | | `5` | telemetry Hz per node |
| `--alert-prob` | | `0.02` | random-alert probability per sample per node (`0` = only hard-brake alerts) |
| `--reboot-after` | | `0` | simulate a reboot (odo_m back to 0) every N s, 0 = never |
| `--count` | | `0` | stop after N samples per node (0 = forever) |
| `--seed` | | none | reproducible values |

**ACL (dev only):** the Pi broker restricts each user to `v2v/<user>/...` (`gateway/pi/acl`), so with
one `--username` the simulator can no longer publish as several node ids there. Use the laptop broker
(`gateway/docker-compose.yml`), or run one simulator per user with `--node-id <user>`.

Each node has its own connection, LWT (`offline`, retained) and retained `online` on connect.
Distance is `null` (and `sensor_ok` bit0 cleared) ~5 % of samples.

Commands (DEC-013): each node also subscribes to `v2v/{node_id}/cmd` and `v2v/all/cmd` and prints one
log line per command (`would actuate`, `would stop actuator`, or `ignored: <reason>`). It validates
like `#/$defs/cmd`, dedupes by `(origin, seq)`, does not actuate and never publishes an alert in
response. To test beside real boards, use other ids (`--nodes sim-01,sim-02`) so the real retained
status is not overwritten.
