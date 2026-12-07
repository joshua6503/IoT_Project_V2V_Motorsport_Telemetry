#!/usr/bin/env python3
"""Fan PID dashboard (Control Theory line C, D-FAN-9): reads node B's serial port, shows the speed loop live.

Node B prints "[fan] ..." lines (node_fan.cpp, D-FAN-8): CSV data every 50 ms, events and command replies.
This dashboard parses them (fan_link.py), plots reference / speed / duty / error, measures step responses
(fan_metrics.py), sends the serial commands and records CSV captures for the report. MQTT is not used
(D-FAN-7). The MP2 dashboard (dashboard/python/) is separate and unchanged.

    python dashboard/fan-pid/fan_dashboard.py               # serial, first CH340 / CP210x port found
    python dashboard/fan-pid/fan_dashboard.py --port COM7
    python dashboard/fan-pid/fan_dashboard.py --sim         # no hardware: simulated fan
    python dashboard/fan-pid/fan_dashboard.py --replay capture.csv [--events capture.log|.txt] [--speed 1]
    python dashboard/fan-pid/fan_dashboard.py --replay capture.csv --speed 0 --snap-at 300,320 \
        --snap-dir out --snap-names a,b --snap-window 30 --snap-exit   # screenshots of the whole window

The UI is in Spanish; code and comments are in English. Close the Arduino IDE Serial Monitor first:
a serial port can only be opened by one program.
"""
from __future__ import annotations

import argparse
import os
import queue
import sys
import time
from collections import deque
from datetime import datetime

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import fan_link  # noqa: E402
import fan_metrics as fm  # noqa: E402
import fan_replay  # noqa: E402

try:
    import tkinter as tk
    from tkinter import messagebox, ttk
except ImportError:  # headless Python without Tk
    tk = ttk = messagebox = None

try:
    import matplotlib
    matplotlib.use("TkAgg")
    from matplotlib.backends.backend_tkagg import FigureCanvasTkAgg
    from matplotlib.figure import Figure
except ImportError:
    FigureCanvasTkAgg = Figure = None

HERE = os.path.dirname(os.path.abspath(__file__))
CAPTURE_DIR = os.path.join(HERE, "captures")
DRAIN_MS = 50            # queue drain period
REDRAW_MS = 200          # plot redraw period (5 Hz)
METRICS_MS = 1000        # step metrics recomputed once a second
FRESH_S = 0.5            # "datos frescos" turns red after this without a "d" line
STORE_S = 600            # samples kept in memory (10 min), also while paused
LOG_LINES = 200
WINDOWS_S = (10, 30, 60)
SIMC = (1.23, 1.47, 0.0)
SUP_COLORS = {0: "#2e9e4f", 1: "#d62728", 2: "#e67e22", 3: "#d4ac0d"}
SUP_SHADE = {1: "#d62728", 2: "#e67e22", 3: "#d4ac0d"}
EVENT_COLORS = {"alert": "#d62728", "clear": "#2e9e4f", "mode": "#7f7f7f", "gains": "#8e44ad", "cal": "#1f77b4"}
REPLAY_COLOR = "#c0392b"
SNAP_SETTLE_MS = 1500    # wait after a forced redraw before the screenshot


def parse_args(argv=None):
    p = argparse.ArgumentParser(description="Fan PID dashboard (node B serial port)")
    p.add_argument("--port", default=None,
                   help="serial port (default: the first CH340 / CP210x USB-serial port found)")
    p.add_argument("--baud", type=int, default=fan_link.DEFAULT_BAUD)
    p.add_argument("--sim", action="store_true", help="simulated fan, no hardware")
    rp = p.add_argument_group("replay (recorded capture, no serial port is opened)")
    rp.add_argument("--replay", metavar="CSV", help="capture CSV ([fan] hdr columns + t_pc)")
    rp.add_argument("--events", metavar="LOG|TXT",
                    help="bench .log or dashboard .txt with the events (default: same name as the CSV)")
    rp.add_argument("--speed", type=float, default=1.0, help="replay speed (1 = real time, 0 = as fast as possible)")
    rp.add_argument("--gains", metavar="KP,TI,TD", help="gains in force at the start, when the events do not say")
    rp.add_argument("--snap-at", metavar="T1,T2,...", help="node times [s] where a PNG of the window is saved")
    rp.add_argument("--snap-dir", default=".", help="folder for the PNGs")
    rp.add_argument("--snap-names", metavar="N1,N2,...", help="PNG names (without .png), one per --snap-at time")
    rp.add_argument("--snap-window", type=int, default=30, help="plot window [s] for the screenshots")
    rp.add_argument("--snap-exit", action="store_true", help="close the dashboard after the last screenshot")
    args = p.parse_args(argv)
    if args.replay and (args.sim or args.port):
        p.error("--replay cannot be combined with --sim or --port")
    if (args.snap_at or args.events) and not args.replay:
        p.error("--snap-at / --events need --replay")
    args.snap_ms = [int(round(float(x) * 1000)) for x in args.snap_at.split(",")] if args.snap_at else []
    args.snap_names_list = args.snap_names.split(",") if args.snap_names else []
    if args.snap_names_list and len(args.snap_names_list) != len(args.snap_ms):
        p.error("--snap-names needs one name per --snap-at time")
    if args.gains:
        try:
            args.gains = tuple(float(x) for x in args.gains.split(","))
            assert len(args.gains) == 3
        except (ValueError, AssertionError):
            p.error("--gains is KP,TI,TD")
    return args


def window_bbox(root) -> tuple[int, int, int, int]:
    """Screen box of the whole top-level window (title bar included) for ImageGrab."""
    root.update_idletasks()
    try:
        import ctypes
        from ctypes import wintypes
        hwnd = int(root.wm_frame(), 16)
        rect = wintypes.RECT()
        if ctypes.windll.dwmapi.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(rect), ctypes.sizeof(rect)) == 0:
            return rect.left, rect.top, rect.right, rect.bottom   # DWMWA_EXTENDED_FRAME_BOUNDS
    except Exception:  # noqa: BLE001 - not Windows: client area only
        pass
    x, y = root.winfo_rootx(), root.winfo_rooty()
    return x, y, x + root.winfo_width(), y + root.winfo_height()


class FanDashboard:
    def __init__(self, root, args):
        self.root = root
        self.args = args
        self.link = None
        self.columns = fan_link.DEFAULT_COLUMNS
        self.samples: deque = deque(maxlen=int(STORE_S * 1000 / 50))  # (t_s, row, t_pc)
        self.events: deque = deque(maxlen=500)                          # (t_s, kind, text)
        self.cmd_times: deque = deque(maxlen=100)                       # step commands, device time
        self.t_base_ms = None
        self.t_prev_ms = None
        self.last_d_pc = 0.0
        self.last_row = None
        self.last_mode = None
        self.paused = False
        self.gains = SIMC
        self.steps: list[fm.StepResult] = []
        self.rec_file = None
        self.rec_path = None
        self.rec_events: list[str] = []
        self.alt_job = None
        self.alt_hi = False
        self.replay = None
        self.replay_state = ""
        self.snap_i = 0
        if args.replay:
            self.replay = fan_replay.load_replay(args.replay, args.events, args.gains)
            self.t_base_ms = 0       # replay: the time axis is the node clock (t_ms / 1000), as in the CSV

        title = "Ventilador PID — nodo B" + (" (simulador)" if args.sim else "")
        if self.replay:
            title += f" — REPRODUCCIÓN de {self.replay.name}"
        root.title(title)
        root.geometry("1400x900")
        if self.replay:
            # DPI-aware process (main): lay out as a 1920x1080 screen at 100 %, so the whole window fits
            root.tk.call("tk", "scaling", 96 / 72)
            root.geometry("1920x1080+0+0")
            try:
                root.state("zoomed")
            except tk.TclError:
                pass
        self._build_ui()
        if args.sim or self.replay:
            self.connect()
        if self.replay:
            self._disable_controls()
            for note in self.replay.notes:
                self._log(f"-- {note}")
            if self.replay.gains0 is not None:
                self._log(f"-- ganancias al inicio: {self.replay.gains0} ({self.replay.gains0_src})")
            if args.snap_ms:
                root.attributes("-topmost", True)
        root.after(DRAIN_MS, self._drain)
        root.after(REDRAW_MS, self._redraw)
        root.after(METRICS_MS, self._update_metrics)
        root.protocol("WM_DELETE_WINDOW", self.on_close)

    # ------------------------------------------------------------------ UI
    def _build_ui(self):
        top = ttk.Frame(self.root, padding=4)
        top.pack(side=tk.TOP, fill=tk.X)
        self._build_conn(top)

        body = ttk.Panedwindow(self.root, orient=tk.HORIZONTAL)
        body.pack(fill=tk.BOTH, expand=True)
        left = ttk.Frame(body)
        right = ttk.Frame(body, width=380)
        self.right = right
        body.add(left, weight=4)
        body.add(right, weight=1)

        self._build_live(left)
        self._build_plots(left)
        self._build_controls(right)
        self._build_metrics(right)
        self._build_log(right)

    def _build_conn(self, parent):
        ttk.Label(parent, text="Puerto:").pack(side=tk.LEFT)
        ports = fan_link.list_ports()
        port, port_msg = (self.args.port, f"puerto: {self.args.port}") if self.args.port else fan_link.detect_port()
        self.port_var = tk.StringVar(value=port or "")
        self.port_box = ttk.Combobox(parent, textvariable=self.port_var, width=10, values=ports)
        self.port_box.pack(side=tk.LEFT, padx=2)
        ttk.Button(parent, text="↻", width=3, command=self._refresh_ports).pack(side=tk.LEFT)
        ttk.Label(parent, text=f"{self.args.baud} baud").pack(side=tk.LEFT, padx=6)
        self.conn_btn = ttk.Button(parent, text="Conectar", command=self.toggle_connect)
        self.conn_btn.pack(side=tk.LEFT, padx=4)
        self.conn_widgets = [self.port_box, self.conn_btn]
        if self.args.sim:
            self.port_box.configure(state="disabled")
            self.conn_btn.configure(state="disabled")
        self.fresh_lbl = tk.Label(parent, text="● sin datos", fg="#d62728", font=("Segoe UI", 10, "bold"))
        self.fresh_lbl.pack(side=tk.LEFT, padx=10)
        if self.replay:
            self._build_replay_bar(parent)
        self.status_var = tk.StringVar(value="Desconectado. Cierra el Monitor Serie del Arduino IDE antes de conectar."
                                       + ("" if self.args.sim or self.replay else f" {port_msg}."))
        if self.replay:
            self.status_var.set("Datos grabados: no se abre ningún puerto serie y no se envía ningún comando.")
        ttk.Label(parent, textvariable=self.status_var).pack(side=tk.LEFT, padx=6)

        self.rec_btn = ttk.Button(parent, text="● Grabar", command=self.toggle_record)
        self.rec_btn.pack(side=tk.RIGHT, padx=2)
        self.rec_label = tk.StringVar(value="prueba")
        rec_entry = ttk.Entry(parent, textvariable=self.rec_label, width=14)
        rec_entry.pack(side=tk.RIGHT)
        ttk.Label(parent, text="Etiqueta:").pack(side=tk.RIGHT)
        png_btn = ttk.Button(parent, text="Exportar PNG", command=self.export_png)
        png_btn.pack(side=tk.RIGHT, padx=6)
        self.conn_widgets += [self.rec_btn, rec_entry, png_btn]

    def _build_replay_bar(self, parent):
        sp = self.args.speed
        speed = "máx" if sp <= 0 else f"{sp:g}"
        tk.Label(parent, text=f"Reproducción: {self.replay.name} ×{speed}", fg="white", bg=REPLAY_COLOR,
                 font=("Segoe UI", 11, "bold"), padx=8).pack(side=tk.LEFT, padx=6)
        self.replay_pos = tk.StringVar(value="")
        ttk.Label(parent, textvariable=self.replay_pos, font=("Segoe UI", 9)).pack(side=tk.LEFT, padx=4)
        self.replay_btn = ttk.Button(parent, text="⏸ Pausa", command=self.toggle_replay)
        self.replay_btn.pack(side=tk.LEFT, padx=2)
        ttk.Label(parent, text="Ir a t [s]:").pack(side=tk.LEFT, padx=(8, 0))
        self.seek_var = tk.StringVar(value=f"{self.replay.t0_ms / 1000:.1f}")
        e = ttk.Entry(parent, textvariable=self.seek_var, width=8)
        e.pack(side=tk.LEFT)
        e.bind("<Return>", lambda _e: self.seek_replay())
        ttk.Button(parent, text="Ir", width=4, command=self.seek_replay).pack(side=tk.LEFT, padx=2)

    def _disable_controls(self):
        """Replay: every control that would talk to node B or write a capture is disabled."""
        def walk(w):
            for c in w.winfo_children():
                if isinstance(c, (ttk.Button, ttk.Entry, ttk.Spinbox, ttk.Scale)):
                    try:
                        c.configure(state="disabled")
                    except tk.TclError:
                        pass
                walk(c)
        walk(self.right)
        for w in self.conn_widgets:
            w.configure(state="disabled")

    def _big(self, parent, title, col, row=0, size=22):
        f = ttk.Frame(parent, padding=(8, 2))
        f.grid(row=row, column=col, sticky="nw")
        ttk.Label(f, text=title, foreground="#555").pack(anchor="w")
        var = tk.StringVar(value="--")
        ttk.Label(f, textvariable=var, font=("Segoe UI", size, "bold")).pack(anchor="w")
        return var

    def _build_live(self, parent):
        live = ttk.Frame(parent, padding=4)
        live.pack(side=tk.TOP, fill=tk.X)
        self.v_rpm = self._big(live, "RPM actual", 0, size=30)
        self.v_target = self._big(live, "Velocidad objetivo", 1)
        self.v_err = self._big(live, "Error r − y", 2)
        self.v_u = self._big(live, "Duty u", 3)

        bars = ttk.Frame(live, padding=(8, 2))
        bars.grid(row=0, column=4, sticky="nw")
        self.tps_bar, self.tps_txt = self._bar(bars, "TPS", 0)
        self.brk_bar, self.brk_txt = self._bar(bars, "Freno", 1)
        self.v_refs = tk.StringVar(value="ref_drv -- / ref --")
        ttk.Label(bars, textvariable=self.v_refs).grid(row=2, column=0, columnspan=3, sticky="w")

        info = ttk.Frame(live, padding=(8, 2))
        info.grid(row=0, column=5, sticky="nw")
        self.v_mode = tk.StringVar(value="Modo: --")
        ttk.Label(info, textvariable=self.v_mode, font=("Segoe UI", 11, "bold")).pack(anchor="w")
        self.sup_lbl = tk.Label(info, text="Supervisor: --", fg="white", bg="#7f7f7f",
                                font=("Segoe UI", 11, "bold"), padx=6)
        self.sup_lbl.pack(anchor="w", pady=2)
        self.v_misc = tk.StringVar(value="rpm_max -- · rechazos --")
        ttk.Label(info, textvariable=self.v_misc).pack(anchor="w")
        self.v_gains = tk.StringVar(value="Kp -- Ti -- Td --")
        ttk.Label(info, textvariable=self.v_gains).pack(anchor="w")

    def _bar(self, parent, title, row):
        ttk.Label(parent, text=title, width=6).grid(row=row, column=0, sticky="w")
        bar = ttk.Progressbar(parent, length=140, maximum=100)
        bar.grid(row=row, column=1, padx=4)
        txt = tk.StringVar(value="--")
        ttk.Label(parent, textvariable=txt, width=7).grid(row=row, column=2, sticky="w")
        return bar, txt

    def _build_plots(self, parent):
        bar = ttk.Frame(parent, padding=(4, 0))
        bar.pack(side=tk.TOP, fill=tk.X)
        ttk.Label(bar, text="Ventana:").pack(side=tk.LEFT)
        self.win_var = tk.IntVar(value=30)
        for w in WINDOWS_S:
            ttk.Radiobutton(bar, text=f"{w} s", value=w, variable=self.win_var).pack(side=tk.LEFT)
        self.pause_btn = ttk.Button(bar, text="⏸ Pausar", command=self.toggle_pause)
        self.pause_btn.pack(side=tk.LEFT, padx=10)

        self.fig = Figure(figsize=(9, 6.5), dpi=100)
        self.ax_v = self.fig.add_subplot(311)
        self.ax_u = self.fig.add_subplot(312, sharex=self.ax_v)
        self.ax_e = self.fig.add_subplot(313, sharex=self.ax_v)
        self.ax_rpm = self.ax_v.twinx()
        self.fig.subplots_adjust(left=0.07, right=0.92, top=0.96, bottom=0.07, hspace=0.25)
        self.canvas = FigureCanvasTkAgg(self.fig, master=parent)
        self.canvas.get_tk_widget().pack(fill=tk.BOTH, expand=True)

    def _build_controls(self, parent):
        box = ttk.LabelFrame(parent, text="Modo", padding=4)
        box.pack(fill=tk.X, padx=4, pady=2)
        ttk.Button(box, text="Automático (a)", command=lambda: self.send("a")).grid(row=0, column=0, sticky="ew")
        ttk.Button(box, text="Sin control / pot directo (p)", command=lambda: self.send("p")).grid(
            row=0, column=1, columnspan=2, sticky="ew")
        self.o_var = tk.DoubleVar(value=50.0)
        ttk.Button(box, text="Lazo abierto fijo (o)", command=lambda: self.send(f"o {self.o_var.get():.1f}")).grid(
            row=1, column=0, sticky="ew")
        ttk.Spinbox(box, from_=0, to=100, increment=5, textvariable=self.o_var, width=6).grid(row=1, column=1)
        ttk.Label(box, text="%").grid(row=1, column=2, sticky="w")
        self.r_var = tk.DoubleVar(value=50.0)
        ttk.Button(box, text="Referencia fija (r)", command=lambda: self.send_ref(self.r_var.get())).grid(
            row=2, column=0, sticky="ew")
        ttk.Spinbox(box, from_=0, to=100, increment=5, textvariable=self.r_var, width=6).grid(row=2, column=1)
        ttk.Label(box, text="%").grid(row=2, column=2, sticky="w")

        st = ttk.LabelFrame(parent, text="Escalones", padding=4)
        st.pack(fill=tk.X, padx=4, pady=2)
        ttk.Button(st, text="r 40", command=lambda: self.send_ref(40)).grid(row=0, column=0)
        ttk.Button(st, text="r 70", command=lambda: self.send_ref(70)).grid(row=0, column=1)
        self.alt_btn = ttk.Button(st, text="Escalón 40↔70", command=self.toggle_alternate)
        self.alt_btn.grid(row=0, column=2, padx=4)
        ttk.Label(st, text="cada").grid(row=0, column=3)
        self.alt_n = tk.DoubleVar(value=8.0)
        ttk.Spinbox(st, from_=2, to=60, increment=1, textvariable=self.alt_n, width=4).grid(row=0, column=4)
        ttk.Label(st, text="s").grid(row=0, column=5)

        g = ttk.LabelFrame(parent, text="Ganancias PI(D)", padding=4)
        g.pack(fill=tk.X, padx=4, pady=2)
        self.kp_var = tk.StringVar(value=f"{SIMC[0]:.3f}")
        self.ti_var = tk.StringVar(value=f"{SIMC[1]:.3f}")
        self.td_var = tk.StringVar(value=f"{SIMC[2]:.3f}")
        for i, (lbl, var) in enumerate((("Kp", self.kp_var), ("Ti [s]", self.ti_var), ("Td [s]", self.td_var))):
            ttk.Label(g, text=lbl).grid(row=0, column=2 * i)
            ttk.Entry(g, textvariable=var, width=7).grid(row=0, column=2 * i + 1, padx=2)
        ttk.Button(g, text="Aplicar (k)", command=self.apply_gains).grid(row=1, column=0, columnspan=3, sticky="ew")
        ttk.Button(g, text="SIMC", command=self.simc).grid(row=1, column=3, columnspan=3, sticky="ew")

        misc = ttk.LabelFrame(parent, text="Otros", padding=4)
        misc.pack(fill=tk.X, padx=4, pady=2)
        ttk.Button(misc, text="Recalibrar rpm_max (c)", command=self.recalibrate).grid(row=0, column=0, sticky="ew")
        ttk.Button(misc, text="Estado (?)", command=lambda: self.send("?")).grid(row=0, column=1, sticky="ew")
        self.h_ms = tk.IntVar(value=3000)
        ttk.Button(misc, text="Frenado (h)", command=self.brake_test).grid(row=2, column=0, sticky="ew")
        hf = ttk.Frame(misc)
        hf.grid(row=2, column=1, sticky="w")
        ttk.Spinbox(hf, from_=0, to=10000, increment=500, textvariable=self.h_ms, width=6).pack(side=tk.LEFT)
        ttk.Label(hf, text="ms").pack(side=tk.LEFT)
        self.free_var = tk.StringVar()
        e = ttk.Entry(misc, textvariable=self.free_var, width=22)
        e.grid(row=1, column=0, sticky="ew", pady=2)
        e.bind("<Return>", lambda _e: self.send_free())
        ttk.Button(misc, text="Enviar", command=self.send_free).grid(row=1, column=1, sticky="ew")

        if self.args.sim:
            sim = ttk.LabelFrame(parent, text="Simulador (solo --sim)", padding=4)
            sim.pack(fill=tk.X, padx=4, pady=2)
            self.sim_tps = tk.DoubleVar(value=40.0)
            self.sim_brk = tk.DoubleVar(value=0.0)
            ttk.Label(sim, text="TPS").grid(row=0, column=0)
            ttk.Scale(sim, from_=0, to=100, variable=self.sim_tps, length=200,
                      command=lambda v: self.send(f"sim tps {float(v):.1f}", quiet=True)).grid(row=0, column=1, columnspan=2)
            ttk.Label(sim, text="Freno").grid(row=1, column=0)
            ttk.Scale(sim, from_=0, to=100, variable=self.sim_brk, length=200,
                      command=lambda v: self.send(f"sim brake {float(v):.1f}", quiet=True)).grid(row=1, column=1, columnspan=2)
            self.sim_hold = tk.IntVar(value=3000)
            ttk.Button(sim, text="Alerta hard_brake", command=lambda: self.send(f"sim alert {self.sim_hold.get()}")).grid(
                row=2, column=0)
            ttk.Spinbox(sim, from_=100, to=10000, increment=500, textvariable=self.sim_hold, width=6).grid(row=2, column=1)
            ttk.Button(sim, text="Clear", command=lambda: self.send("sim clear")).grid(row=2, column=2)

    def _build_metrics(self, parent):
        box = ttk.LabelFrame(parent, text="Métricas de escalón, lazo cerrado a/r, y filtrado 0.5 s (últimos 10)", padding=4)
        box.pack(fill=tk.BOTH, padx=4, pady=2)
        cols = ("hora", "de_a", "tr", "ts", "mp", "ess", "umax")
        heads = ("Hora", "De → a [%]", "t_r [s]", "t_s [s]", "M_p [%]", "e_ss [%]", "u máx")
        widths = (62, 90, 52, 62, 52, 56, 64)
        self.tree = ttk.Treeview(box, columns=cols, show="headings", height=10)
        for c, h, w in zip(cols, heads, widths):
            self.tree.heading(c, text=h)
            self.tree.column(c, width=w, anchor="center")
        self.tree.pack(fill=tk.X)
        row = ttk.Frame(box)
        row.pack(fill=tk.X)
        ttk.Label(row, text="Banda t_s [%]").pack(side=tk.LEFT)
        self.band_var = tk.DoubleVar(value=fm.LIVE_BAND_PCT)
        ttk.Spinbox(row, from_=0.5, to=10, increment=0.5, textvariable=self.band_var, width=5).pack(side=tk.LEFT)
        ttk.Button(row, text="Copiar tabla", command=self.copy_metrics).pack(side=tk.RIGHT)

    def _build_log(self, parent):
        box = ttk.LabelFrame(parent, text="Registro (no [fan] d)", padding=4)
        box.pack(fill=tk.BOTH, expand=True, padx=4, pady=2)
        self.log = tk.Text(box, height=10, wrap="none", font=("Consolas", 8))
        sb = ttk.Scrollbar(box, command=self.log.yview)
        self.log.configure(yscrollcommand=sb.set, state="disabled")
        sb.pack(side=tk.RIGHT, fill=tk.Y)
        self.log.pack(fill=tk.BOTH, expand=True)

    # ------------------------------------------------------------------ connection
    def _refresh_ports(self):
        self.port_box.configure(values=fan_link.list_ports())
        if not self.port_var.get():
            port, msg = fan_link.detect_port()
            self.port_var.set(port or "")
            self.status_var.set(msg)

    def toggle_connect(self):
        if self.link is None:
            self.connect()
        else:
            self.disconnect()

    def connect(self):
        if self.replay:
            self.link = fan_replay.ReplayLink(self.replay, self.args.speed, self.args.snap_ms)
        elif self.args.sim:
            self.link = fan_link.SimLink()
        else:
            port = self.port_var.get().strip()
            if not port:
                self.status_var.set("Elige un puerto (no se detectó ningún CH340 / CP210x).")
                return
            self.link = fan_link.SerialLink(port, self.args.baud)
        self.link.start()
        self.conn_btn.configure(text="Desconectar")

    def disconnect(self):
        if self.link is not None:
            self.link.stop()
            self.link = None
        self.conn_btn.configure(text="Conectar")
        self.status_var.set("Desconectado")
        self._stop_alternate()

    def send(self, cmd: str, quiet: bool = False) -> None:
        if self.link is None or not self.link.write(cmd):
            self._log(f"!! no enviado (sin conexión): {cmd}")
            return
        if not quiet:
            self._log(f">> {cmd}")
        self._record_event(f">> {cmd}")

    def send_ref(self, pct: float) -> None:
        if self.last_row is not None:
            self.cmd_times.append(self._t_s(self.last_row["t_ms"]))
        self.send(f"r {float(pct):.1f}")

    def send_free(self):
        cmd = self.free_var.get().strip()
        if cmd:
            if cmd.startswith("r ") and self.last_row is not None:
                self.cmd_times.append(self._t_s(self.last_row["t_ms"]))
            self.send(cmd)
            self.free_var.set("")

    def apply_gains(self):
        try:
            kp, ti, td = float(self.kp_var.get()), float(self.ti_var.get()), float(self.td_var.get())
        except ValueError:
            messagebox.showerror("Ganancias", "Kp, Ti y Td deben ser números (Ti = 0 desactiva la integral).")
            return
        self.send(f"k {kp:g} {ti:g} {td:g}")

    def simc(self):
        self.kp_var.set(f"{SIMC[0]:.3f}")
        self.ti_var.set(f"{SIMC[1]:.3f}")
        self.td_var.set(f"{SIMC[2]:.3f}")
        self.apply_gains()

    def brake_test(self):
        """Local cooperative-brake test: "h <ms>" takes the same path as a remote hard_brake (src=serial)."""
        try:
            ms = int(self.h_ms.get())
        except (tk.TclError, ValueError):
            ms = 3000
        self.send(f"h {max(0, min(ms, 10000))}")

    def recalibrate(self):
        if messagebox.askokcancel("Recalibrar rpm_max",
                                  "El ventilador irá al 100 % durante 6 s y luego se guarda la mediana de RPM del "
                                  "último segundo como rpm_max. ¿Continuar?"):
            self.send("c")

    def toggle_alternate(self):
        if self.alt_job is None:
            self.alt_btn.configure(text="■ Detener 40↔70")
            self.alt_hi = False
            self._alternate()
        else:
            self._stop_alternate()

    def _alternate(self):
        self.alt_hi = not self.alt_hi
        self.send_ref(70 if self.alt_hi else 40)
        try:
            n = max(1.0, float(self.alt_n.get()))
        except (tk.TclError, ValueError):
            n = 8.0
        self.alt_job = self.root.after(int(n * 1000), self._alternate)

    def _stop_alternate(self):
        if self.alt_job is not None:
            self.root.after_cancel(self.alt_job)
            self.alt_job = None
        self.alt_btn.configure(text="Escalón 40↔70")

    # ------------------------------------------------------------------ incoming data
    def _t_s(self, t_ms: int) -> float:
        return (t_ms - (self.t_base_ms or 0)) / 1000.0

    def _drain(self):
        n = 0
        if self.link is not None:
            try:
                while n < 2000:
                    kind, t_pc, payload = self.link.q.get_nowait()
                    n += 1
                    if kind == "line":
                        self._handle_line(payload, t_pc)
                    elif kind == "status":
                        self.status_var.set(payload)
                        self._log(f"-- {payload}")
                    elif kind == "connected":
                        self.send("l 1")
                        self.send("?")
                    elif kind == "cmd":                      # replay: a command sent during the capture
                        self._log(f">> {payload}")
                        if payload.startswith("r ") and self.last_row is not None:
                            self.cmd_times.append(self._t_s(self.last_row["t_ms"]))
                    elif kind == "gains0":
                        self._set_gains({"kp": payload[0], "ti": payload[1], "td": payload[2]})
                    elif kind == "reset":
                        self._replay_reset()
                    elif kind == "end":
                        self.replay_state = "end"
                    elif kind == "snap":
                        self._on_snap(payload)
                        break
            except queue.Empty:
                pass
        if self.replay:
            self._replay_status()
        else:
            fresh = (time.time() - self.last_d_pc) < FRESH_S
            self.fresh_lbl.configure(text="● datos frescos" if fresh else "● sin datos",
                                     fg="#2e9e4f" if fresh else "#d62728")
        self.root.after(DRAIN_MS, self._drain)

    # ------------------------------------------------------------------ replay
    def _replay_status(self):
        if self.replay_state == "end":
            txt, fg = "■ fin de la grabación", "#7f7f7f"
        elif self.link is not None and self.link.paused:
            txt, fg = "⏸ en pausa", "#e67e22"
        else:
            txt, fg = "▶ reproduciendo", "#2e9e4f"
        self.fresh_lbl.configure(text=txt, fg=fg)
        if self.link is not None:
            self.replay_btn.configure(text="▶ Continuar" if self.link.paused else "⏸ Pausa")
        t = self._t_s(self.last_row["t_ms"]) if self.last_row else self.replay.t0_ms / 1000
        self.replay_pos.set(f"t = {t:.1f} s  (grabación {self.replay.t0_ms / 1000:.1f}–{self.replay.t1_ms / 1000:.1f} s)")

    def toggle_replay(self):
        if self.link is None:
            return
        if self.link.paused:
            self.link.resume()
        else:
            self.link.pause()

    def seek_replay(self):
        try:
            t = float(self.seek_var.get().replace(",", "."))
        except ValueError:
            self.status_var.set("Ir a t: escribe un tiempo en segundos (reloj del nodo)")
            return
        self.replay_state = ""
        self.link.seek(int(round(t * 1000)))

    def _replay_reset(self):
        self.samples.clear()
        self.events.clear()
        self.cmd_times.clear()
        self.steps = []
        self.tree.delete(*self.tree.get_children())
        self.last_row = self.last_mode = self.t_prev_ms = None
        self.replay_state = ""
        self._log("-- salto hacia atrás: la reproducción vuelve a empezar desde el inicio de la grabación")

    def _on_snap(self, t_ms: int):
        """Every item before t_ms is processed and the replay is paused: redraw, wait, grab the window."""
        self.win_var.set(self.args.snap_window)
        self._replay_status()
        self._update_live()
        self._draw()
        self._compute_metrics()
        self.canvas.draw()
        self.root.lift()
        self.root.update()
        self.root.after(SNAP_SETTLE_MS, lambda: self._grab(t_ms))

    def _grab(self, t_ms: int):
        from PIL import ImageGrab

        self.root.update()
        names = self.args.snap_names_list
        name = names[self.snap_i] if self.snap_i < len(names) else f"replay_t{t_ms / 1000:.1f}"
        os.makedirs(self.args.snap_dir, exist_ok=True)
        path = os.path.join(self.args.snap_dir, name + ".png")
        bbox = window_bbox(self.root)
        ImageGrab.grab(bbox=bbox, all_screens=True).save(path)
        print(f"snap t={t_ms / 1000:.2f} s -> {path} bbox={bbox}", flush=True)
        self.snap_i += 1
        if self.snap_i >= len(self.args.snap_ms) and self.args.snap_exit:
            self.root.after(200, self.on_close)
            return
        self.link.resume()

    def _handle_line(self, line: str, t_pc: float):
        ev = fan_link.parse_line(line, self.columns)
        kind = ev[0]
        if kind == "d":
            self._on_data(ev[1], t_pc)
            return
        self._log(line)
        t_now = self._t_s(self.last_row["t_ms"]) if self.last_row else 0.0
        if kind == "hdr":
            self.columns = ev[1]
            self._record_event(line)
        elif kind == "ev":
            name, kv = ev[1], ev[2]
            if name == "gains":
                self._set_gains(kv)
            if name in ("alert", "clear", "gains", "cal"):
                self.events.append((t_now, name, line[6:]))
            self._record_event(line)
        elif kind == "ok":
            kv = ev[2]
            if ev[1].startswith("?") and "kp" in kv:
                self._set_gains(kv)
            self._record_event(line)
        elif kind == "err":
            self.status_var.set(f"nodo B: err {ev[1]}")
            self._record_event(line)

    def _set_gains(self, kv: dict):
        try:
            self.gains = (float(kv["kp"]), float(kv["ti"]), float(kv["td"]))
        except (KeyError, ValueError):
            return
        self.v_gains.set(f"Kp {self.gains[0]:.3f}  Ti {self.gains[1]:.3f} s  Td {self.gains[2]:.3f} s")
        if self.replay:   # replay: the gain fields show the gains in force at that moment of the capture
            for var, v in zip((self.kp_var, self.ti_var, self.td_var), self.gains):
                var.set(f"{v:.3f}")

    def _on_data(self, row: dict, t_pc: float):
        t_ms = row["t_ms"]
        if self.t_base_ms is None or (self.t_prev_ms is not None and t_ms < self.t_prev_ms):
            if self.t_prev_ms is not None:
                self._log("-- tiempo del nodo reiniciado: se limpia la captura en memoria")
            self.t_base_ms = t_ms
            self.samples.clear()
            self.events.clear()
            self.cmd_times.clear()
        self.t_prev_ms = t_ms
        t = self._t_s(t_ms)
        if self.last_mode is not None and row["mode"] != self.last_mode:
            self.events.append((t, "mode", f"modo {self.last_mode}→{row['mode']}"))
        self.last_mode = row["mode"]
        self.samples.append((t, row, t_pc))
        self.last_row = row
        self.last_d_pc = time.time()
        if self.rec_file is not None:
            vals = [str(row[c]) if not isinstance(row[c], float) else f"{row[c]:g}" for c in self.columns]
            self.rec_file.write(",".join(vals) + f",{t_pc:.3f}\n")

    # ------------------------------------------------------------------ periodic UI updates
    def _update_live(self):
        r = self.last_row
        if r is None:
            return
        rpm_max = r["rpm_max"] or 1.0
        err = r["ref"] - r["y"]
        self.v_rpm.set(f"{r['rpm']:.0f}")
        self.v_target.set(f"{r['ref'] * rpm_max / 100:.0f} rpm · {r['ref']:.1f} %")
        self.v_err.set(f"{err:+.1f} % · {err * rpm_max / 100:+.0f} rpm")
        self.v_u.set(f"{r['u']:.1f} %")
        self.tps_bar["value"] = r["tps"]
        self.brk_bar["value"] = r["brake"]
        self.tps_txt.set(f"{r['tps']:.1f} %")
        self.brk_txt.set(f"{r['brake']:.1f} %")
        self.v_refs.set(f"ref_drv {r['ref_drv']:.1f} %  /  ref {r['ref']:.1f} %")
        self.v_mode.set(f"Modo: {r['mode']} — {fan_link.MODE_NAMES.get(r['mode'], '?')}")
        sup = int(r["sup"])
        name = fan_link.SUP_NAMES[sup] if 0 <= sup < len(fan_link.SUP_NAMES) else str(sup)
        self.sup_lbl.configure(text=f"Supervisor: {name}", bg=SUP_COLORS.get(sup, "#7f7f7f"))
        self.v_misc.set(f"rpm_max {r['rpm_max']:.0f} · rechazos {r['rej']}")

    def _window(self):
        if not self.samples:
            return []
        t_end = self.samples[-1][0]
        t0 = t_end - self.win_var.get()
        return [s for s in self.samples if s[0] >= t0]

    def _redraw(self):
        try:
            self._update_live()
            if not self.paused:
                self._draw()
        finally:
            self.root.after(REDRAW_MS, self._redraw)

    def _draw(self):
        win = self._window()
        for ax in (self.ax_v, self.ax_u, self.ax_e, self.ax_rpm):
            ax.clear()
        if not win:
            self.canvas.draw_idle()
            return
        t = [s[0] for s in win]
        ref = [s[1]["ref"] for s in win]
        y = [s[1]["y"] for s in win]
        drv = [s[1]["ref_drv"] for s in win]
        u = [s[1]["u"] for s in win]
        e = [a - b for a, b in zip(ref, y)]
        rpm_max = win[-1][1]["rpm_max"] or 1.0

        self.ax_v.plot(t, ref, color="#1f77b4", lw=1.6, label="ref")
        self.ax_v.plot(t, y, color="#d62728", lw=1.2, label="y")
        self.ax_v.plot(t, drv, color="#7f7f7f", lw=1.0, ls="--", label="ref_drv")
        self.ax_v.set_ylabel("Velocidad [%]")
        self.ax_v.legend(loc="upper left", fontsize=8, ncol=3)
        lo, hi = -5, 115
        self.ax_v.set_ylim(lo, hi)
        self.ax_rpm.set_ylim(lo * rpm_max / 100, hi * rpm_max / 100)
        self.ax_rpm.yaxis.tick_right()
        self.ax_rpm.yaxis.set_label_position("right")  # clear() moves the twin axis back to the left
        self.ax_rpm.set_ylabel("RPM")

        self.ax_u.plot(t, u, color="#2ca02c", lw=1.2)
        for lim in (0, 100):
            self.ax_u.axhline(lim, color="#999", lw=0.8, ls=":")
        self.ax_u.set_ylim(-5, 105)
        self.ax_u.set_ylabel("u [%]")

        self.ax_e.plot(t, e, color="#9467bd", lw=1.1)
        self.ax_e.axhline(0, color="#999", lw=0.8, ls=":")
        self.ax_e.set_ylabel("r − y [%]")
        self.ax_e.set_xlabel("t [s] (reloj del nodo)")

        # shade supervisor activity
        start, cur = None, 0
        for s in win + [(t[-1], {"sup": 0}, 0)]:
            sv = int(s[1]["sup"])
            if sv != cur:
                if start is not None and cur in SUP_SHADE:
                    for ax in (self.ax_v, self.ax_u, self.ax_e):
                        ax.axvspan(start, s[0], color=SUP_SHADE[cur], alpha=0.12, lw=0)
                start, cur = s[0], sv
        # events
        for te, kind, _txt in self.events:
            if t[0] <= te <= t[-1]:
                for ax in (self.ax_v, self.ax_u, self.ax_e):
                    ax.axvline(te, color=EVENT_COLORS.get(kind, "#555"), lw=0.9, ls="-." if kind == "mode" else "-")
        self.ax_v.set_xlim(t[-1] - self.win_var.get(), t[-1])
        for ax in (self.ax_v, self.ax_u, self.ax_e):
            ax.grid(True, alpha=0.3)
        self.canvas.draw_idle()

    def _closed_loop_runs(self):
        """Contiguous runs of closed-loop samples (mode a or r): open loop and calibration are not steps."""
        runs, cur = [], []
        for s in self.samples:
            if s[1]["mode"] in ("a", "r"):
                cur.append(fm.Sample(s[0], s[1]["ref"], s[1]["y"], s[1]["u"]))
            elif cur:
                runs.append(cur)
                cur = []
        if cur:
            runs.append(cur)
        return runs

    def _update_metrics(self):
        try:
            self._compute_metrics()
        finally:
            self.root.after(METRICS_MS, self._update_metrics)

    def _compute_metrics(self):
        if not self.samples:
            return
        try:
            band = float(self.band_var.get())
        except (tk.TclError, ValueError):
            band = fm.LIVE_BAND_PCT
        steps = []
        for run in self._closed_loop_runs():
            steps += fm.analyze(run, band_pct=band, smooth_s=fm.DEFAULT_SMOOTH_S, cmd_times=[c for c in self.cmd_times
                                                               if run[0].t < c <= run[-1].t])
        self.steps = steps[-10:]
        self.tree.delete(*self.tree.get_children())
        for s in reversed(self.steps):
            self.tree.insert("", tk.END, values=(self._clock(s.t0),) + s.row())

    def _clock(self, t_s: float) -> str:
        """Laptop wall-clock time of device time t_s (from the matching sample)."""
        for s in self.samples:
            if s[0] >= t_s:
                return datetime.fromtimestamp(s[2]).strftime("%H:%M:%S")
        return "--"

    def metrics_text(self) -> str:
        lines = ["hora\tde_a\tt_r_s\tt_s_s\tM_p_pct\te_ss_pct\tu_max"]
        for s in self.steps:
            lines.append("\t".join((self._clock(s.t0),) + s.row()))
        return "\n".join(lines)

    def copy_metrics(self):
        self.root.clipboard_clear()
        self.root.clipboard_append(self.metrics_text())
        self.status_var.set("Tabla de métricas copiada al portapapeles")

    def toggle_pause(self):
        if self.replay:          # replay: the plot pause pauses the replay itself
            self.toggle_replay()
            return
        self.paused = not self.paused
        self.pause_btn.configure(text="▶ Reanudar" if self.paused else "⏸ Pausar")

    # ------------------------------------------------------------------ recording
    def _stem(self) -> str:
        label = "".join(ch if ch.isalnum() or ch in "-_" else "_" for ch in self.rec_label.get().strip()) or "captura"
        return os.path.join(CAPTURE_DIR, datetime.now().strftime("%Y-%m-%d_%H%M%S") + "_" + label)

    def toggle_record(self):
        if self.rec_file is None:
            os.makedirs(CAPTURE_DIR, exist_ok=True)
            self.rec_path = self._stem()
            self.rec_file = open(self.rec_path + ".csv", "w", encoding="utf-8", newline="\n")
            self.rec_file.write(",".join(self.columns) + ",t_pc\n")
            self.rec_events = [f"# start {datetime.now().isoformat(timespec='seconds')} "
                               f"port={getattr(self.link, 'port', '-')} gains={self.gains}"]
            self.rec_btn.configure(text="■ Detener")
            self.status_var.set(f"Grabando en {self.rec_path}.csv")
        else:
            self.rec_file.close()
            self.rec_file = None
            self.rec_events.append(f"# stop {datetime.now().isoformat(timespec='seconds')}")
            with open(self.rec_path + ".txt", "w", encoding="utf-8", newline="\n") as f:
                f.write("\n".join(self.rec_events) + "\n\n# step metrics\n" + self.metrics_text() + "\n")
            self.rec_btn.configure(text="● Grabar")
            self.status_var.set(f"Guardado: {self.rec_path}.csv / .txt")

    def _record_event(self, text: str):
        if self.rec_file is not None:
            t = self._t_s(self.last_row["t_ms"]) if self.last_row else 0.0
            self.rec_events.append(f"{datetime.now().strftime('%H:%M:%S.%f')[:-3]}\tt={t:.2f}s\t{text}")

    def export_png(self):
        os.makedirs(CAPTURE_DIR, exist_ok=True)
        path = self._stem() + ".png"
        self.fig.savefig(path, dpi=150)
        self.status_var.set(f"PNG exportado: {path}")

    # ------------------------------------------------------------------ misc
    def _log(self, text: str):
        self.log.configure(state="normal")
        self.log.insert(tk.END, text + "\n")
        extra = int(self.log.index("end-1c").split(".")[0]) - LOG_LINES
        if extra > 0:
            self.log.delete("1.0", f"{extra + 1}.0")
        self.log.see(tk.END)
        self.log.configure(state="disabled")

    def on_close(self):
        self._stop_alternate()
        if self.rec_file is not None:
            self.toggle_record()
        if self.link is not None:
            self.link.stop()
        self.root.destroy()


def main(argv=None) -> int:
    args = parse_args(argv)
    if tk is None or Figure is None:
        print("Tkinter and matplotlib are required: pip install -r dashboard/fan-pid/requirements.txt",
              file=sys.stderr)
        return 1
    if args.replay:
        try:
            fan_replay.load_csv(args.replay)
        except OSError as exc:
            print(f"--replay: {exc}", file=sys.stderr)
            return 1
        if args.snap_ms:
            try:
                from PIL import ImageGrab  # noqa: F401
            except ImportError:
                print("--snap-at needs Pillow: pip install pillow", file=sys.stderr)
                return 1
        try:  # physical pixels, so the screenshot box matches the window on scaled displays
            import ctypes
            ctypes.windll.shcore.SetProcessDpiAwareness(2)
        except Exception:  # noqa: BLE001 - not Windows
            pass
    elif not args.sim:
        try:
            import serial  # noqa: F401
        except ImportError:
            print("pyserial is required: pip install -r dashboard/fan-pid/requirements.txt", file=sys.stderr)
            return 1
    root = tk.Tk()
    FanDashboard(root, args)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
