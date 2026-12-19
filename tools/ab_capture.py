#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ab_capture.py - scope capture + scanline metrics for the A/B test.

Fixes over the first version:
  * dt is read from :WAV:XINC? AFTER the acquisition, and additionally
    calibrated against HSYNC as a ruler. The pre-arm :ACQ:SRAT? value can
    be wrong by a large factor (observed 250x).
  * first_off subtracts a*dt, not the raw sample index.
  * HSYNC period per line is measured, not just its median.
  * Window targets a full frame (372 lines x 45.77 us = 17 ms).
  * Chunked RAW fetch, so the whole record is read, not just the first 1M.

Wiring: CH1 = VIDEO, CH2 = HSYNC, probes x10.
"""

import argparse
import json
import os
import sys
import time

import numpy as np

try:
    import pyvisa
except ImportError:
    sys.exit("pip install pyvisa pyvisa-py")

HERE = os.path.dirname(os.path.abspath(__file__))
RUNS = os.path.join(HERE, "ab_runs")
REPORTS = os.path.join(HERE, "ab_reports")

THR = 2.5
HYST = 1.0
ZERO_CODE = 127
STEP_PER_VDIV = 0.034133
SCALE = 2.0
PROBE = 10.0
HSYNC_NOM_US = 3845.0 / 84.0e6 * 1e6      # 45.7738 us
# The scope picks SR from timebase and depth; :ACQ:SRAT? can be stale, so
# XINC after acquisition is authoritative. depth * dt = window.
#   fine : 1M  x 3.2 ns = 3.2 ms  ~70 lines  -> precise magnitude
#   frame: 10M x 3.2 ns = 32 ms   ~700 lines -> full band census
MODES = {
    "fine":  (266.7e-6, 1000000),
    "frame": (2.667e-3, 10000000),
    "auto":  (2e-3,     1000000),
}
CHUNK = 100000


def log(*a):
    print(*a, flush=True)


def connect(ip, timeout=60000):
    rm = pyvisa.ResourceManager("@py")
    cands = [f"TCPIP0::{ip}::inst0::INSTR", f"TCPIP::{ip}::inst0::INSTR",
             f"TCPIP0::{ip}::INSTR", f"TCPIP::{ip}::INSTR",
             f"TCPIP0::{ip}::5025::SOCKET", f"TCPIP::{ip}::5025::SOCKET"]
    last = None
    for res in cands:
        try:
            inst = rm.open_resource(res)
        except Exception as e:
            last = e
            continue
        try:
            inst.read_termination = "\n"
            inst.write_termination = "\n"
            inst.timeout = timeout
            try:
                inst.chunk_size = 1024 * 1024
            except Exception:
                pass
            log("connected:", res, "->", inst.query("*IDN?").strip())
            return inst
        except Exception as e:
            last = e
            try:
                inst.close()
            except Exception:
                pass
    raise SystemExit("cannot connect: %s" % last)


def q(inst, cmd):
    try:
        return inst.query(cmd).strip()
    except Exception:
        return None


def qf(inst, cmds):
    for c in cmds:
        v = q(inst, c)
        if v:
            try:
                return float(v.split()[0])
            except Exception:
                pass
    return None


def ieee_block(inst, cmd):
    inst.write(cmd)
    first = inst.read_bytes(1)
    if first != b"#":
        raise RuntimeError("unexpected response start %r" % first)
    nd = int(inst.read_bytes(1).decode("ascii"))
    n = int(inst.read_bytes(nd).decode("ascii"))
    return inst.read_bytes(n)


def setup(inst, mode="auto"):
    tdiv, depth_req = MODES.get(mode, MODES["auto"])
    inst.write("*CLS")
    inst.write(":STOP")
    time.sleep(0.2)
    for ch in (1, 2):
        inst.write(f":CHAN{ch}:DISP ON")
        inst.write(f":CHAN{ch}:PROB {PROBE:g}")
        inst.write(f":CHAN{ch}:COUP DC")
        inst.write(f":CHAN{ch}:OFFS 0")
        inst.write(f":CHAN{ch}:SCAL {SCALE:g}")
    inst.write(":CHAN3:DISP OFF")
    inst.write(":CHAN4:DISP OFF")
    inst.write(f":TIM:MAIN:SCAL {tdiv:.9g}")
    tb = qf(inst, [":TIM:MAIN:SCAL?", ":TIMebase:MAIN:SCALe?"])
    log(f"  timebase req={tdiv*1e3:.4f} ms/div actual={tb}")
    inst.write(":TIM:MAIN:OFFS 0")
    inst.write(":TRIG:MODE EDGE")
    inst.write(":TRIG:EDGE:SOUR CHAN2")
    inst.write(":TRIG:EDGE:SLOP POS")
    inst.write(f":TRIG:EDGE:LEV {THR:g}")
    inst.write(":TRIG:SWE NORM")

    best = None
    for d in [depth_req]:
        inst.write(f":ACQ:MDEP {d}")
        time.sleep(0.2)
        act = qf(inst, [":ACQ:MDEP?", ":ACQuire:MDEPth?"])
        sr = qf(inst, [":ACQ:SRAT?", ":ACQuire:SRATe?"])
        if not sr or sr <= 0:
            continue
        dt = 1.0 / sr
        depth = int(act) if act else d
        win = depth * dt
        log(f"  req={d} actual={depth} SR={sr/1e6:.3f} MSa/s "
            f"dt={dt*1e9:.3f} ns win={win*1e3:.3f} ms")
        if best is None or win > best[2]:
            best = (depth, dt, win)
        break
    if best is None:
        raise SystemExit("cannot configure depth / sample rate")
    depth, dt, win = best
    log(f"selected depth={depth} dt={dt*1e9:.3f} ns window={win*1e3:.3f} ms")
    return depth, dt


def arm(inst):
    st = (q(inst, ":ACQ:STATE?") or "").upper()
    if st not in ("ON", "1", "RUN", "RUNNING"):
        inst.write(":RUN")
        time.sleep(0.4)
    inst.write(":SINGle")
    time.sleep(0.5)
    t0 = time.time()
    forced = False
    while time.time() - t0 < 60:
        s = (q(inst, ":ACQ:STATE?") or "").upper()
        t = (q(inst, ":TRIG:STAT?") or "").upper()
        if s in ("OFF", "STOP", "STOPPED", "IDLE") or t in ("STOP", "TD", "TRIG"):
            return True
        if t == "WAIT" and time.time() - t0 > 8 and not forced:
            log("  trigger WAIT, sending TFORce")
            inst.write(":TFORce")
            forced = True
        time.sleep(0.25)
    return False


def fetch(inst, ch, depth):
    inst.write(f":WAV:SOUR CHAN{ch}")
    inst.write(":WAV:MODE RAW")
    inst.write(":WAV:FORM BYTE")
    # Reset the window: a previous channel's STAR/STOP makes POIN? report
    # only that chunk, which silently truncates the whole capture.
    inst.write(":WAV:STAR 1")
    inst.write(f":WAV:STOP {int(depth)}")
    time.sleep(0.2)

    expected = SCALE * STEP_PER_VDIV * (PROBE / 10.0)
    yinc = qf(inst, [":WAV:YINC?", ":WAVeform:YINc?"])
    if not yinc or not (0.75 * expected <= yinc <= 1.25 * expected):
        yinc = expected
    xinc = qf(inst, [":WAV:XINC?", ":WAVeform:XINc?"])
    total = qf(inst, [":WAV:POIN?", ":WAVeform:POINts?"])
    total = int(total) if total and total > 0 else 0
    log(f"  CH{ch}: POIN={total} XINC={xinc} YINC={yinc:.6f}")
    if total <= 0:
        raise SystemExit("waveform point count unavailable")

    parts = []
    start = 1
    while start <= total:
        stop = min(start + CHUNK - 1, total)
        inst.write(f":WAV:STAR {start}")
        inst.write(f":WAV:STOP {stop}")
        payload = ieee_block(inst, ":WAV:DATA?")
        arr = np.frombuffer(payload, dtype=np.uint8)
        if arr.size == 0:
            break
        parts.append(arr)
        start = stop + 1
    codes = np.concatenate(parts).astype(np.float32)
    volts = (codes - np.float32(ZERO_CODE)) * np.float32(yinc)
    log(f"  CH{ch}: got {volts.size} points, "
        f"min={volts.min():.2f} max={volts.max():.2f}")
    return volts, xinc


def edges(x):
    up = THR + HYST / 2.0
    lo = THR - HYST / 2.0
    ui = np.flatnonzero((x[:-1] < up) & (x[1:] >= up)) + 1
    di = np.flatnonzero((x[:-1] > lo) & (x[1:] <= lo)) + 1
    i = j = 0
    state = 1 if x[0] >= up else (0 if x[0] <= lo else None)
    rise, fall = [], []
    while i < len(ui) or j < len(di):
        if j >= len(di) or (i < len(ui) and ui[i] < di[j]):
            idx, typ = int(ui[i]), 1
            i += 1
        else:
            idx, typ = int(di[j]), -1
            j += 1
        if typ == 1:
            if state == 0:
                rise.append(idx)
            state = 1
        else:
            if state == 1:
                fall.append(idx)
            state = 0
    return np.array(rise, dtype=int), np.array(fall, dtype=int)


def metrics(video, hsync, dt):
    hr, _ = edges(hsync)
    vr, _ = edges(video)
    if hr.size < 20:
        raise SystemExit("too few HSYNC edges: %d" % hr.size)

    guard = max(1, int(0.5e-6 / dt))
    margin = max(1, int(0.5e-6 / dt))
    rows = []
    for k in range(hr.size - 1):
        a, b = int(hr[k]), int(hr[k + 1])
        if b - a < 20:
            continue
        seg = video[a:b]
        high_us = float(np.count_nonzero(seg > THR)) * dt * 1e6
        period_us = (b - a) * dt * 1e6
        lo, hi = a + guard, b - margin
        sel = vr[(vr >= lo) & (vr < hi)]
        first_off = float((sel[0] - a) * dt * 1e6) if sel.size else float("nan")
        rows.append((k, first_off, high_us, period_us, int(sel.size)))
    arr = np.array(rows, dtype=float)
    return {
        "line": arr[:, 0].astype(int),
        "first_off_us": arr[:, 1],
        "high_us": arr[:, 2],
        "period_us": arr[:, 3],
        "n_rise": arr[:, 4].astype(int),
    }


def stats(v):
    v = np.asarray(v, dtype=float)
    v = v[np.isfinite(v)]
    if v.size < 12:
        return {}
    d = v - np.median(v)
    lag1 = float(np.corrcoef(d[:-1], d[1:])[0, 1]) if d.size > 2 else float("nan")
    ev, od = v[0::2], v[1::2]
    return {
        "n": int(v.size),
        "median": float(np.median(v)),
        "mean": float(np.mean(v)),
        "std_ns": float(np.std(v) * 1000.0),
        "even_mean": float(np.mean(ev)),
        "odd_mean": float(np.mean(od)),
        "even_odd_delta_ns": float((np.mean(ev) - np.mean(od)) * 1000.0),
        "lag1_autocorr": lag1,
        "p05": float(np.percentile(v, 5)),
        "p95": float(np.percentile(v, 95)),
    }

TOTAL_LINES = 372
VISIBLE_LINES = 350
VBLANK_LINES = TOTAL_LINES - VISIBLE_LINES   # 22


def blank_stats(high_us, thr_us=1.0):
    """
    Vertical blanking is 22 lines per frame and is CORRECT, not a defect.
    Classify runs by length so blanking is never counted as lost lines.
    """
    b = np.asarray(high_us, dtype=float) < thr_us
    runs = []
    cur = 0
    for v in b:
        if v:
            cur += 1
        elif cur:
            runs.append(cur)
            cur = 0
    if cur:
        runs.append(cur)
    vblank = [r for r in runs if abs(r - VBLANK_LINES) <= 2]
    odd = [r for r in runs if abs(r - VBLANK_LINES) > 2]
    return {
        "blank_lines": int(b.sum()),
        "blank_pct": float(100.0 * b.mean()) if b.size else 0.0,
        "blank_runs": len(runs),
        "longest_blank_run": max(runs) if runs else 0,
        "vblank_runs": len(vblank),
        "vblank_lines": int(sum(vblank)),
        "unexpected_blank_runs": len(odd),
        "unexpected_blank_lines": int(sum(odd)),
    }


def active_stats(high_us, thr_us=1.0):
    """Stats over lit lines only; blanking must not dominate std."""
    v = np.asarray(high_us, dtype=float)
    return stats(v[v >= thr_us])
    b = np.asarray(high_us, dtype=float) < thr_us
    runs = []
    cur = 0
    for v in b:
        if v:
            cur += 1
        elif cur:
            runs.append(cur)
            cur = 0
    if cur:
        runs.append(cur)
    return {
        "blank_lines": int(b.sum()),
        "blank_pct": float(100.0 * b.mean()) if b.size else 0.0,
        "blank_runs": len(runs),
        "longest_blank_run": max(runs) if runs else 0,
    }


def image_sha(variant):
    p = os.path.join(REPORTS, "variant_%s.txt" % variant)
    if not os.path.isfile(p):
        return None
    for line in open(p, "r", encoding="utf-8"):
        if line.startswith("sha256"):
            return line.split(":", 1)[1].strip()
    return None


def cmd_capture(a):
    variant = a.variant.upper()
    out = os.path.join(RUNS, variant)
    os.makedirs(out, exist_ok=True)

    inst = connect(a.ip)
    try:
        depth, dt_setup = setup(inst, a.mode)
        log("arming SINGLE...")
        if not arm(inst):
            raise SystemExit("scope did not stop; check trigger and probe")
        log("stopped, fetching")
        v, xinc1 = fetch(inst, 1, depth)
        h, xinc2 = fetch(inst, 2, depth)
    finally:
        try:
            inst.write(":STOP")
            inst.close()
        except Exception:
            pass

    n = min(v.size, h.size)
    v, h = v[:n], h[:n]

    dt = None
    src = "setup"
    for x in (xinc1, xinc2):
        if x and x > 0:
            dt = float(x)
            src = "xinc"
            break
    if dt is None:
        dt = dt_setup
    log(f"dt initial ({src}) = {dt*1e9:.4f} ns")

    hr, _ = edges(h)
    if hr.size < 20:
        raise SystemExit("too few HSYNC edges after fetch")
    raw_period_us = float(np.median(np.diff(hr))) * dt * 1e6
    ratio = raw_period_us / HSYNC_NOM_US
    cal = "none"
    if not (0.98 <= ratio <= 1.02):
        dt = dt / ratio
        cal = "hsync_ruler x%.6g" % (1.0 / ratio)
        log(f"WARNING: HSYNC read {raw_period_us:.3f} us, expected "
            f"{HSYNC_NOM_US:.3f} us. dt corrected by 1/{ratio:.6g} -> "
            f"{dt*1e9:.4f} ns")
    else:
        log(f"HSYNC ruler OK: {raw_period_us:.4f} us")

    np.savez_compressed(os.path.join(out, "trace.npz"),
                        Time=np.arange(n) * dt, CH1=v, CH2=h)
    m = metrics(v, h, dt)
    np.savez_compressed(os.path.join(out, "lines.npz"), **m)

    res = {
        "variant": variant,
        "image_sha256": image_sha(variant),
        "when": time.strftime("%Y-%m-%d %H:%M:%S"),
        "dt_ns": dt * 1e9,
        "dt_source": src,
        "dt_calibration": cal,
        "mode": a.mode,
        "points": int(n),
        "window_ms": n * dt * 1e3,
        "lines": int(m["line"].size),
        "n_rise_median": float(np.median(m["n_rise"])),
        "first_off": stats(m["first_off_us"]),
        "high_us": stats(m["high_us"]),
        "period_us": stats(m["period_us"]),
        "blank": blank_stats(m["high_us"]),
        "high_active": active_stats(m["high_us"]),
    }
    with open(os.path.join(out, "metrics.json"), "w", encoding="utf-8") as f:
        json.dump(res, f, indent=2, ensure_ascii=False)
    print_report(res)


def print_report(r):
    print()
    print("=" * 74)
    print("VARIANT %s   image %s" % (r["variant"], (r["image_sha256"] or "?")[:16]))
    print("=" * 74)
    print("dt=%.4f ns (%s, cal=%s)  points=%d  window=%.3f ms  lines=%d"
          % (r["dt_ns"], r["dt_source"], r["dt_calibration"],
             r["points"], r["window_ms"], r["lines"]))
    print("median VIDEO rises per line = %.1f  (1 = white)" % r["n_rise_median"])
    bl = r.get("blank", {})
    print("vertical blanking: %d runs, %d lines (normal, %d per frame)"
          % (bl.get("vblank_runs", 0), bl.get("vblank_lines", 0), VBLANK_LINES))
    print("UNEXPECTED blank: %d runs, %d lines  <- defect if non-zero"
          % (bl.get("unexpected_blank_runs", 0), bl.get("unexpected_blank_lines", 0)))
    ha = r.get("high_active", {})
    if ha:
        print("lit lines only: median=%.4f us std=%.1f ns even_odd=%+.1f ns lag1=%+.3f"
              % (ha["median"], ha["std_ns"], ha["even_odd_delta_ns"], ha["lag1_autocorr"]))
    for key in ("first_off", "high_active", "period_us"):
        s = r[key]
        if not s:
            print("%s: not enough lines" % key)
            continue
        print("%s:" % key)
        print("  n=%d median=%.4f std=%.1f ns p05=%.4f p95=%.4f"
              % (s["n"], s["median"], s["std_ns"], s["p05"], s["p95"]))
        print("  even=%.4f odd=%.4f DELTA=%+.1f ns lag1=%+.3f"
              % (s["even_mean"], s["odd_mean"], s["even_odd_delta_ns"],
                 s["lag1_autocorr"]))


def cmd_compare(a):
    out = []
    for v in ("A", "B"):
        p = os.path.join(RUNS, v, "metrics.json")
        if not os.path.isfile(p):
            sys.exit("missing metrics for %s" % v)
        out.append(json.load(open(p, "r", encoding="utf-8")))
    ra, rb = out
    print()
    print("=" * 82)
    print("A = no spacer   B = 12 NOP spacer")
    print("=" * 82)
    print("image A: %s" % ra["image_sha256"])
    print("image B: %s" % rb["image_sha256"])
    if ra["image_sha256"] == rb["image_sha256"]:
        print("WARNING: identical images")
    for r in (ra, rb):
        print("%s: dt=%.4f ns cal=%s window=%.2f ms lines=%d"
              % (r["variant"], r["dt_ns"], r["dt_calibration"],
                 r["window_ms"], r["lines"]))
    print()
    hdr = "%-30s %14s %14s %14s" % ("metric", "A", "B", "B-A")
    print(hdr)
    print("-" * len(hdr))
    for f in ("vblank_runs", "vblank_lines",
              "unexpected_blank_runs", "unexpected_blank_lines"):
        va, vb = ra.get("blank", {}).get(f), rb.get("blank", {}).get(f)
        if va is not None and vb is not None:
            print("%-30s %14.3f %14.3f %+14.3f" % ("blank." + f, va, vb, vb - va))
    print()
    for key in ("first_off", "high_us", "period_us"):
        for f in ("median", "std_ns", "even_odd_delta_ns", "lag1_autocorr"):
            va, vb = ra[key].get(f), rb[key].get(f)
            if va is None or vb is None:
                continue
            print("%-30s %14.3f %14.3f %+14.3f" % (key + "." + f, va, vb, vb - va))


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("capture")
    c.add_argument("variant", type=str.upper)
    c.add_argument("--ip", required=True, help="scope IP, e.g. 192.168.1.50")
    c.add_argument("--mode", default="fine", choices=["fine", "frame", "auto"])
    c.set_defaults(fn=cmd_capture)
    k = sub.add_parser("compare")
    k.set_defaults(fn=cmd_compare)
    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()