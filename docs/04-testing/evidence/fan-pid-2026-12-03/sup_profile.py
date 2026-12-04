"""Cooperative-brake profile from a bench .log: event times, supervisor transitions, delay to y dropping."""
import statistics as st
import sys

NAMES = ("NORMAL", "BRAKE", "HOLD", "RECOVER")
rows, events = [], []
pending = []
for line in open(sys.argv[1], encoding="utf-8"):
    _, _, body = line.rstrip("\n").partition(" ")
    if body.startswith("[fan] ev ") or body.startswith(">> "):
        pending.append(body)
    elif body.startswith("[fan] d "):
        f = body[8:].split(",")
        r = dict(t=int(f[0]), mode=f[1], sup=int(f[2]), tps=float(f[3]), brake=float(f[4]), ref_drv=float(f[5]),
                 ref=float(f[6]), y=float(f[7]), u=float(f[8]), rpm=float(f[9]))
        for p in pending:
            events.append((r["t"], p))   # event applied in the cycle of this sample
        pending = []
        rows.append(r)
if not rows:
    sys.exit("no data")
t0 = rows[0]["t"]
print("events (t from the first sample, s):")
for t, e in events:
    if not e.startswith(">>"):
        print(f"  {(t - t0) / 1000:7.2f}  {e}")
print("supervisor transitions:")
prev = rows[0]["sup"]
for r in rows[1:]:
    if r["sup"] != prev:
        print(f"  {(r['t'] - t0) / 1000:7.2f}  {NAMES[prev]} -> {NAMES[r['sup']]}  ref {r['ref']:.1f} y {r['y']:.1f} u {r['u']:.1f}")
        prev = r["sup"]
for t, e in events:
    if "ev alert" not in e:
        continue
    i = next(k for k, r in enumerate(rows) if r["t"] >= t)
    base = [r["y"] for r in rows[max(0, i - 20):i]]
    if not base:
        continue
    m, s = st.mean(base), st.pstdev(base)
    thr = m - max(2.0, 3 * s)
    j = next((k for k in range(i, len(rows)) if rows[k]["y"] < thr), None)
    k_ref = next((k for k in range(i, len(rows)) if rows[k]["ref"] < rows[i - 1]["ref"] - 0.05), None)
    msg = f"  alert at {(t - t0) / 1000:.2f} s ({e.split('ev alert ')[1]}): y before {m:.1f} (sd {s:.2f})"
    if k_ref is not None:
        msg += f"; ref starts down after {(rows[k_ref]['t'] - t) / 1000:.2f} s"
    if j is not None:
        msg += f"; y below {thr:.1f} after {(rows[j]['t'] - t) / 1000:.2f} s"
    print(msg)
mins = min(rows, key=lambda r: r["y"])
print(f"min y {mins['y']:.1f} at {(mins['t'] - t0) / 1000:.2f} s; min ref {min(r['ref'] for r in rows):.1f}; "
      f"u {min(r['u'] for r in rows):.1f}..{max(r['u'] for r in rows):.1f}")
