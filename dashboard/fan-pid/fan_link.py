"""Serial link to node B for the fan PID dashboard (no GUI).

- `parse_line()` turns one text line from node B into an event tuple (only "[fan] ..." lines are data).
- `SerialLink` reads the serial port in a thread and puts (t_pc, line) tuples in a queue; it reconnects
  when the USB cable comes back. pyserial is imported only here, so the parser and the tests do not need it.
- `SimLink` has the same interface and runs a simulated fan (bench model K=1.08, tau=1.47 s, L=0.37 s,
  Ts=50 ms) with the same PI, supervisor and driver reference as firmware/common/src/fan_ctrl.c, and
  answers the same serial commands (D-FAN-8, plus "h [ms]"), and sim-only ones: "sim tps <pct>", "sim brake <pct>",
  "sim alert <hold_ms>", "sim clear".

Line format (node_fan.cpp, D-FAN-8):
    [fan] hdr t_ms,mode,sup,tps,brake,ref_drv,ref,y,u,rpm,rpm_max,rej
    [fan] d 12345,a,0,62.0,0.0,71.5,71.5,70.9,58.3,1276,1800,0
    [fan] ev alert hold_ms=3000 src=ble     [fan] ev clear     [fan] ev cal rpm_max=1795
    [fan] ev gains kp=1.230 ti=1.470 td=0.000
    [fan] ok ...                            [fan] err ...
"""
from __future__ import annotations

import math
import queue
import random
import threading
import time
from collections import deque

PREFIX = "[fan] "
DEFAULT_COLUMNS = ("t_ms", "mode", "sup", "tps", "brake", "ref_drv", "ref", "y", "u", "rpm", "rpm_max", "rej")
INT_COLUMNS = {"t_ms", "sup", "rej"}
STR_COLUMNS = {"mode"}
MODE_NAMES = {"a": "Automático", "o": "Lazo abierto fijo", "p": "Sin control (pot directo)", "r": "Referencia fija"}
SUP_NAMES = ("NORMAL", "BRAKE", "HOLD", "RECOVER")
DEFAULT_BAUD = 115200


# ---------------------------------------------------------------------------
# Parser
# ---------------------------------------------------------------------------

def parse_kv(text: str) -> dict[str, str]:
    """'a=1 b=x' -> {'a': '1', 'b': 'x'}; tokens without '=' are ignored."""
    out = {}
    for tok in text.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            out[k] = v
    return out


def parse_data(fields: str, columns: tuple[str, ...] = DEFAULT_COLUMNS) -> dict | None:
    """One CSV data row -> dict with typed values, or None when malformed."""
    parts = fields.strip().split(",")
    if len(parts) != len(columns):
        return None
    row = {}
    try:
        for name, raw in zip(columns, parts):
            if name in STR_COLUMNS:
                row[name] = raw.strip()
            elif name in INT_COLUMNS:
                row[name] = int(raw)
            else:
                v = float(raw)
                if not math.isfinite(v):
                    return None
                row[name] = v
    except ValueError:
        return None
    return row


def parse_line(line: str, columns: tuple[str, ...] = DEFAULT_COLUMNS):
    """Classify one line.

    Returns one of:
        ("hdr", columns_tuple)      ("d", row_dict)      ("ev", name, kv_dict)
        ("ok", text, kv_dict)       ("err", text)        ("bad", line)    ("other", line)
    """
    line = line.rstrip("\r\n")
    if not line.startswith(PREFIX):
        return ("other", line)
    body = line[len(PREFIX):]
    kind, _, rest = body.partition(" ")
    if kind == "hdr":
        cols = tuple(c.strip() for c in rest.split(","))
        return ("hdr", cols) if cols and cols[0] == "t_ms" else ("bad", line)
    if kind == "d":
        row = parse_data(rest, columns)
        return ("d", row) if row is not None else ("bad", line)
    if kind == "ev":
        name, _, kv = rest.partition(" ")
        return ("ev", name, parse_kv(kv)) if name else ("bad", line)
    if kind == "ok":
        return ("ok", rest, parse_kv(rest))
    if kind == "err":
        return ("err", rest)
    return ("other", line)


# ---------------------------------------------------------------------------
# Serial link
# ---------------------------------------------------------------------------

USB_SERIAL_VIDS = {0x1A86: "CH340", 0x10C4: "CP210x"}  # USB-serial bridges of the ESP32 dev kits


def list_ports() -> list[str]:
    try:
        from serial.tools import list_ports as lp
    except ImportError:
        return []
    return sorted(p.device for p in lp.comports())


def pick_port(ports: list[tuple[str, int | None]]) -> tuple[str | None, str]:
    """Choose the node B port from (device, usb_vid) pairs: the first CH340 or CP210x by device name.

    Returns (device or None, message for the user).
    """
    hits = sorted((dev, USB_SERIAL_VIDS[vid]) for dev, vid in ports if vid in USB_SERIAL_VIDS)
    if not hits:
        return None, "no se encontró un puerto CH340 / CP210x: elige el puerto a mano"
    dev, chip = hits[0]
    if len(hits) == 1:
        return dev, f"puerto detectado: {dev} ({chip})"
    others = ", ".join(f"{d} ({c})" for d, c in hits[1:])
    return dev, f"varios puertos USB-serie: uso {dev} ({chip}); también hay {others}"


def detect_port() -> tuple[str | None, str]:
    """pick_port() over the ports present now (pyserial)."""
    try:
        from serial.tools import list_ports as lp
    except ImportError:
        return None, "pyserial no está instalado"
    return pick_port([(p.device, p.vid) for p in lp.comports()])


class SerialLink:
    """Reader thread; lines go to `self.q` as ("line", t_pc, text) or ("status", t_pc, text)."""

    RETRY_S = 1.0

    def __init__(self, port: str, baud: int = DEFAULT_BAUD):
        self.port = port
        self.baud = baud
        self.q: queue.Queue = queue.Queue()
        self._ser = None
        self._lock = threading.Lock()
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self.connected = False

    def start(self) -> None:
        self._stop.clear()
        self._thread = threading.Thread(target=self._run, name="fan-serial", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        with self._lock:
            if self._ser is not None:
                try:
                    self._ser.close()
                except Exception:  # noqa: BLE001 - closing a dead port
                    pass
                self._ser = None
        if self._thread is not None:
            self._thread.join(timeout=2.0)
        self.connected = False

    def write(self, cmd: str) -> bool:
        with self._lock:
            ser = self._ser
            if ser is None:
                return False
            try:
                ser.write((cmd.strip() + "\n").encode("ascii", "replace"))
                return True
            except Exception as exc:  # noqa: BLE001 - any serial error means the port is gone
                self.q.put(("status", time.time(), f"write failed: {exc}"))
                return False

    def _status(self, text: str) -> None:
        self.q.put(("status", time.time(), text))

    def _run(self) -> None:
        import serial  # pyserial

        last_msg = None
        while not self._stop.is_set():
            try:
                ser = serial.Serial(self.port, self.baud, timeout=0.2)
            except serial.SerialException as exc:
                text = str(exc)
                busy = ("PermissionError" in text or "Access is denied" in text or "Acceso denegado" in text
                        or "busy" in text.lower())
                msg = (f"{self.port} ocupado: cierra el Monitor Serie del Arduino IDE (el puerto es exclusivo)"
                       if busy else f"{self.port} no disponible ({text.splitlines()[0] if text else 'error'}); reintentando")
                if msg != last_msg:
                    self._status(msg)
                    last_msg = msg
                self.connected = False
                self._stop.wait(self.RETRY_S)
                continue
            with self._lock:
                self._ser = ser
            self.connected = True
            last_msg = None
            self._status(f"conectado a {self.port} @ {self.baud}")
            self.q.put(("connected", time.time(), self.port))
            buf = b""
            try:
                while not self._stop.is_set():
                    chunk = ser.read(256)
                    if not chunk:
                        continue
                    buf += chunk
                    while b"\n" in buf:
                        raw, buf = buf.split(b"\n", 1)
                        self.q.put(("line", time.time(), raw.decode("utf-8", "replace").rstrip("\r")))
                    if len(buf) > 4096:
                        buf = b""
            except Exception as exc:  # noqa: BLE001 - USB unplugged, etc.
                if not self._stop.is_set():
                    self._status(f"desconectado ({exc}); reintentando")
            finally:
                with self._lock:
                    self._ser = None
                try:
                    ser.close()
                except Exception:  # noqa: BLE001
                    pass
                self.connected = False


# ---------------------------------------------------------------------------
# Simulator: Python port of fan_ctrl.c + the bench plant
# ---------------------------------------------------------------------------

def _clamp_pct(x: float) -> float:
    if not (x > 0.0):
        return 0.0
    return min(x, 100.0)


def driver_ref(tps: float, brake: float, ref_min: float) -> float:
    """D-FAN-5, same as fan_driver_ref()."""
    tps, brake, rmin = _clamp_pct(tps), _clamp_pct(brake), _clamp_pct(ref_min)
    return rmin + (100.0 - rmin) * (tps / 100.0) * (1.0 - brake / 100.0)


class Pid:
    """Same algorithm as fan_pid_t (derivative on measurement, conditional anti-windup)."""

    def __init__(self, kp: float, ti: float, td: float, ts: float, n: float = 10.0):
        self.kp, self.ti, self.td, self.ts, self.n = kp, ti, td, ts, n
        self.u_min, self.u_max, self.anti_windup = 0.0, 100.0, True
        self.i = self.d = self.y_prev = self.e_prev = 0.0

    def set_gains(self, kp: float, ti: float, td: float) -> None:
        kd_old, kd_new = self.kp * self.td, kp * td
        d_new = self.d * kd_new / kd_old if kd_old > 0 and kd_new > 0 else 0.0
        self.i += (self.kp - kp) * self.e_prev + (self.d - d_new)
        self.d, self.kp, self.ti, self.td = d_new, kp, ti, td

    def bumpless(self, u_now: float, sp: float, y: float) -> None:
        sp = _clamp_pct(sp)
        e = sp - y
        self.d, self.y_prev, self.e_prev = 0.0, y, e
        self.i = min(max(u_now, self.u_min), self.u_max) - self.kp * e

    def step(self, sp: float, y: float) -> float:
        sp = _clamp_pct(sp)
        y = min(max(y, 0.0), 200.0)
        e = sp - y
        if self.td > 0 and self.ts > 0 and self.n > 0:
            den = self.td + self.n * self.ts
            self.d = self.td / den * self.d - self.kp * self.td * self.n / den * (y - self.y_prev)
        else:
            self.d = 0.0
        v = self.kp * e + self.i + self.d
        u = min(max(v, self.u_min), self.u_max)
        if self.ti > 0 and self.ts > 0:
            hi = v > self.u_max and e > 0
            lo = v < self.u_min and e < 0
            if not self.anti_windup or not (hi or lo):
                self.i += self.kp * self.ts / self.ti * e
        self.y_prev, self.e_prev = y, e
        return u


class Supervisor:
    """Same state machine as fan_sup_t (D-FAN-6)."""

    NORMAL, BRAKE, HOLD, RECOVER = range(4)

    def __init__(self, level: float, down: float, up: float, ref_min: float):
        self.ref_min = _clamp_pct(ref_min)
        self.level = max(_clamp_pct(level), self.ref_min)
        self.down, self.up = max(down, 0.0), max(up, 0.0)
        self.state = self.NORMAL
        self.ref = 0.0
        self.hold_until = 0

    def alert(self, now_ms: int, hold_ms: int) -> None:
        self.hold_until = (now_ms + hold_ms) & 0xFFFFFFFF
        if self.state in (self.NORMAL, self.RECOVER):
            self.state = self.HOLD if self.ref <= self.level else self.BRAKE

    def clear(self) -> None:
        if self.state in (self.BRAKE, self.HOLD):
            self.state = self.RECOVER

    def _due(self, now_ms: int) -> bool:
        d = (now_ms - self.hold_until) & 0xFFFFFFFF
        return d < 0x80000000

    def step(self, drv: float, now_ms: int, dt: float) -> float:
        drv = _clamp_pct(drv)
        ref = self.ref
        if self.state == self.BRAKE:
            ref = min(ref - self.down * dt, drv)
            if ref <= self.level:
                ref = min(drv, self.level)
                self.state = self.RECOVER if self._due(now_ms) else self.HOLD
        elif self.state == self.HOLD:
            ref = min(drv, self.level)
            if self._due(now_ms):
                self.state = self.RECOVER
        elif self.state == self.RECOVER:
            if drv <= ref:
                ref, self.state = drv, self.NORMAL
            else:
                ref += self.up * dt
                if ref >= drv:
                    ref, self.state = drv, self.NORMAL
        else:
            ref = drv
        self.ref = ref
        return ref


class SimFan:
    """Simulated node B fan: emits the same "[fan] ..." lines and accepts the same commands."""

    K, TAU, L, TS = 1.08, 1.47, 0.37, 0.05
    RPM_TRUE_MAX = 1800.0
    REF_MIN, LEVEL, DOWN, UP = 25.0, 30.0, 40.0, 20.0
    KP, TI, TD = 1.23, 1.47, 0.0

    def __init__(self, emit, seed: int | None = None):
        self.emit = emit
        self.rng = random.Random(seed)
        self.t_ms = 0
        self.a = math.exp(-self.TS / self.TAU)
        self.delay = deque([0.0] * max(1, round(self.L / self.TS)), maxlen=max(1, round(self.L / self.TS)))
        self.x = 0.0  # plant state, % of the true max speed
        self.pid = Pid(self.KP, self.TI, self.TD, self.TS)
        self.sup = Supervisor(self.LEVEL, self.DOWN, self.UP, self.REF_MIN)
        self.mode, self.u_open, self.r_fixed = "a", 0.0, 50.0
        self.rpm_max = 1800.0
        self.tps, self.brake = 40.0, 0.0
        self.log = False
        self.u_last = 0.0
        self.bumpless = False
        self.cal_t0: int | None = None
        self.cal_buf: list[float] = []
        self.rej = 0
        self.last = {}

    # -- commands (D-FAN-8 + sim-only) --
    def command(self, line: str) -> None:
        line = line.strip()
        if not line:
            return
        if line.startswith("sim "):
            self._sim_cmd(line[4:].split())
            return
        c, args = line[0], line[1:].split()

        def pct(i=0):
            v = float(args[i])
            if not 0.0 <= v <= 100.0:
                raise ValueError
            return v

        try:
            if c in "ap" and not args:
                self._mode(c, 0.0)
                self.emit(f"[fan] ok {c}")
            elif c in "or":
                v = pct()
                self._mode(c, v)
                self.emit(f"[fan] ok {c} {v:.1f}")
            elif c == "k":
                if len(args) < 2:
                    raise ValueError
                kp, ti = float(args[0]), float(args[1])
                td = float(args[2]) if len(args) > 2 else self.pid.td
                if min(kp, ti, td) < 0:
                    raise ValueError
                self.pid.set_gains(kp, ti, td)
                self.emit(f"[fan] ok k {kp:.3f} {ti:.3f} {td:.3f}")
                self.emit(f"[fan] ev gains kp={kp:.3f} ti={ti:.3f} td={td:.3f}")
            elif c == "l" and args in (["0"], ["1"]):
                on = args[0] == "1"
                self.emit(f"[fan] ok l {args[0]}")
                if on and not self.log:
                    self.emit("[fan] hdr " + ",".join(DEFAULT_COLUMNS))
                self.log = on
            elif c == "h":
                hold = int(args[0]) if args else 3000
                if not 0 <= hold <= 10000:
                    raise ValueError
                self.sup.alert(self.t_ms, hold)
                self.emit(f"[fan] ok h {hold}")
                self.emit(f"[fan] ev alert hold_ms={hold} src=serial")
            elif c == "c" and not args:
                self.emit("[fan] ok c (100 % for 6000 ms)")
                self.emit("[fan] ev cal_start ms=6000")
                self.cal_t0, self.cal_buf = self.t_ms, []
            elif c == "?":
                l = self.last
                self.emit(f"[fan] ok ? mode={self.mode} sup={self.sup.state} kp={self.pid.kp:.3f} "
                          f"ti={self.pid.ti:.3f} td={self.pid.td:.3f} rpm_max={self.rpm_max:.0f} "
                          f"rpm={l.get('rpm', 0):.0f} ref={l.get('ref', 0):.1f} y={l.get('y', 0):.1f} "
                          f"u={l.get('u', 0):.1f} rej={self.rej} log={int(self.log)} cal={int(self.cal_t0 is not None)} "
                          f"ref_min={self.REF_MIN:.1f} level={self.LEVEL:.1f} down={self.DOWN:.1f} up={self.UP:.1f} ts_ms=50")
            else:
                raise KeyError
        except KeyError:
            self.emit(f"[fan] err unknown command '{line}' (a, p, o <pct>, r <pct>, k <kp> <ti> [td], l 0|1, c, h [ms], ?)")
        except (ValueError, IndexError):
            self.emit(f"[fan] err bad arguments: '{line}'")

    def _sim_cmd(self, args: list[str]) -> None:
        try:
            if args[0] == "tps":
                self.tps = float(args[1])
            elif args[0] == "brake":
                self.brake = float(args[1])
            elif args[0] == "alert":
                hold = int(float(args[1])) if len(args) > 1 else 3000
                hold = min(max(hold, 0), 10000)
                self.sup.alert(self.t_ms, hold)
                self.emit(f"[fan] ev alert hold_ms={hold} src=sim")
            elif args[0] == "clear":
                self.sup.clear()
                self.emit("[fan] ev clear")
            else:
                raise ValueError
        except (ValueError, IndexError):
            self.emit(f"[fan] err sim: {' '.join(args)}")

    def _mode(self, c: str, v: float) -> None:
        was_open = self.mode in "op"
        if c == "o":
            self.u_open = v
        elif c == "r":
            self.r_fixed = v
        if was_open and c in "ar":
            self.bumpless = True
        self.mode = c

    # -- one control period --
    def step(self) -> None:
        self.t_ms = (self.t_ms + int(self.TS * 1000)) & 0xFFFFFFFF
        rpm = max(0.0, self.x * self.RPM_TRUE_MAX / 100.0 + self.rng.gauss(0.0, 6.0)) if self.x > 1.0 else 0.0
        y = rpm / self.rpm_max * 100.0 if self.rpm_max > 0 else 0.0
        drv = driver_ref(self.tps, self.brake, self.REF_MIN)
        ref_sup = self.sup.step(self.r_fixed if self.mode == "r" else drv, self.t_ms, self.TS)
        mode_out = self.mode
        if self.cal_t0 is not None:
            u = ref = 100.0
            mode_out = "o"
            el = (self.t_ms - self.cal_t0) & 0xFFFFFFFF
            if el + 1000 > 6000:
                self.cal_buf.append(rpm)
            if el >= 6000:
                med = sorted(self.cal_buf)[len(self.cal_buf) // 2] if self.cal_buf else 0.0
                if med > 100:
                    self.rpm_max = med
                    self.emit(f"[fan] ev cal rpm_max={self.rpm_max:.0f}")
                else:
                    self.emit(f"[fan] ev cal_fail rpm={med:.0f} rpm_max={self.rpm_max:.0f} (kept)")
                self.cal_t0 = None
                self.bumpless = True
        elif self.mode in "ar":
            ref = ref_sup  # 'r': the supervised fixed reference, as in node_fan.cpp
            if self.bumpless:
                self.pid.bumpless(self.u_last, ref, y)
                self.bumpless = False
            u = self.pid.step(ref, y)
        else:
            ref = self.u_open if self.mode == "o" else ref_sup
            u = ref
        self.u_last = u
        # plant: dead time then first order (y in % of the true max speed)
        self.delay.append(u)
        u_del = self.delay[0]
        self.x = self.a * self.x + (1.0 - self.a) * self.K * u_del
        self.x = min(self.x, 100.0 / 0.95)
        self.last = {"rpm": rpm, "ref": ref, "y": y, "u": u}
        if self.log:
            self.emit(f"[fan] d {self.t_ms},{mode_out},{self.sup.state},{_clamp_pct(self.tps):.1f},"
                      f"{_clamp_pct(self.brake):.1f},{drv:.1f},{ref:.1f},{y:.1f},{u:.1f},{rpm:.0f},"
                      f"{self.rpm_max:.0f},{self.rej}")


class SimLink:
    """Same interface as SerialLink, driven by SimFan in real time (or as fast as possible with speed=0)."""

    def __init__(self, speed: float = 1.0, seed: int | None = None):
        self.q: queue.Queue = queue.Queue()
        self.port = "SIM"
        self.speed = speed
        self.connected = False
        self._lock = threading.Lock()
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self.fan = SimFan(self._emit, seed=seed)

    def _emit(self, text: str) -> None:
        self.q.put(("line", time.time(), text))

    def start(self) -> None:
        self._stop.clear()
        self.connected = True
        self.q.put(("status", time.time(), "simulador (sin hardware): planta K=1.08, τ=1.47 s, L=0.37 s"))
        self.q.put(("connected", time.time(), "SIM"))
        self._thread = threading.Thread(target=self._run, name="fan-sim", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        if self._thread is not None:
            self._thread.join(timeout=2.0)
        self.connected = False

    def write(self, cmd: str) -> bool:
        with self._lock:
            self.fan.command(cmd)
        return True

    def _run(self) -> None:
        period = SimFan.TS / self.speed if self.speed > 0 else 0.0
        nxt = time.monotonic()
        n = 0
        while not self._stop.is_set():
            with self._lock:
                self.fan.step()
            n += 1
            if n % 20 == 0:  # an [st]-like line once a second, as the real node does
                self._emit(f"[st] sim t={self.fan.t_ms} ms")
            if period > 0:
                nxt += period
                delay = nxt - time.monotonic()
                if delay > 0:
                    self._stop.wait(delay)
                else:
                    nxt = time.monotonic()
