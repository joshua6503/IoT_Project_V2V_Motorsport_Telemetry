"""Bench runner for node B fan PID: timed serial commands, CSV + raw log.

python bench.py --port COM3 --out X.csv --dur 60 --cmds "0:l 1" "5:o 40" ... [--reset]
Each data line '[fan] d ...' goes to the CSV (hdr columns + t_pc); every line goes to X.log.
"""
import argparse
import sys
import time

import serial

COLS = "t_ms,mode,sup,tps,brake,ref_drv,ref,y,u,rpm,rpm_max,rej"

ap = argparse.ArgumentParser()
ap.add_argument("--port", default="COM3")
ap.add_argument("--out", required=True)
ap.add_argument("--dur", type=float, required=True)
ap.add_argument("--cmds", nargs="*", default=[])
ap.add_argument("--reset", action="store_true", help="reset the board on open (boot capture)")
ap.add_argument("--quiet", action="store_true")
a = ap.parse_args()

sched = []
for c in a.cmds:
    t, _, cmd = c.partition(":")
    sched.append((float(t), cmd))
sched.sort()

s = serial.Serial()
s.port, s.baudrate, s.timeout = a.port, 115200, 0.05
if not a.reset:
    s.dtr = False
    s.rts = False
s.open()
if a.reset:
    s.dtr = False
    s.rts = True
    time.sleep(0.1)
    s.rts = False

t0 = time.time()
csv = open(a.out, "w", encoding="utf-8", newline="\n")
csv.write(COLS + ",t_pc\n")
log = open(a.out.rsplit(".", 1)[0] + ".log", "w", encoding="utf-8", newline="\n")
buf = b""
i = 0
n_d = 0
while True:
    el = time.time() - t0
    if el >= a.dur:
        break
    while i < len(sched) and sched[i][0] <= el:
        cmd = sched[i][1]
        s.write((cmd + "\n").encode())
        log.write(f"{time.time():.3f} >> {cmd}\n")
        if not a.quiet:
            print(f"[{el:6.1f}] >> {cmd}", flush=True)
        i += 1
    buf += s.read(512)
    while b"\n" in buf:
        raw, buf = buf.split(b"\n", 1)
        line = raw.decode("utf-8", "replace").rstrip("\r")
        tp = time.time()
        log.write(f"{tp:.3f} {line}\n")
        if line.startswith("[fan] d "):
            csv.write(line[8:] + f",{tp:.3f}\n")
            n_d += 1
        elif not a.quiet and not line.startswith("[st]"):
            print(f"[{tp - t0:6.1f}] {line}", flush=True)
csv.close()
log.close()
s.close()
print(f"done: {n_d} data lines -> {a.out}")
