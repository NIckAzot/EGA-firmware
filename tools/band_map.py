#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
band_map.py - find horizontally displaced line bands in saved A/B traces.

The eye reports bands of lines shifted right (dark wedge on the left, lit
wedge protruding on the right) drifting upward. That is a first_off
displacement, NOT a lit-time change, so high_us cannot see it.

Vertical blanking (TOTAL_LINES - VISIBLE_LINES = 22 lines per frame) is
excluded: it is correct behaviour, not a defect.

Usage:
    python tools\\band_map.py
    python tools\\band_map.py --thr 60
"""

import argparse
import os

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
RUNS = os.path.join(HERE, "ab_runs")

THR = 2.5
HYST = 1.0
TOTAL_LINES = 372
VISIBLE_LINES = 350
VBLANK = TOTAL_LINES - VISIBLE_LINES
HSYNC_US = 3845.0 / 84.0e6 * 1e6


def edges(x, thr=THR, hyst=HYST):
    up, lo = thr + hyst / 2.0, thr - hyst / 2.0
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
    return np.array(rise, int), np.array(fall, int)


def runs_of(mask):
    out, start = [], None
    for i, v in enumerate(mask):
        if v and start is None:
            start = i
        elif not v and start is not None:
            out.append((start, i - 1))
            start = None
    if start is not None:
        out.append((start, len(mask) - 1))
    return out


def rolling_median(v, win=31):
    n = v.size
    out = np.full(n, np.nan)
    h = win // 2
    for i in range(n):
        a, b = max(0, i - h), min(n, i + h + 1)
        seg = v[a:b]
        seg = seg[np.isfinite(seg)]
        if seg.size >= 5:
            out[i] = np.median(seg)
    return out


def analyze(variant, thr_ns):
    p = os.path.join(RUNS, variant, "trace.npz")
    if not os.path.isfile(p):
        print("missing trace for %s" % variant)
        return None
    z = np.load(p)
    t, v, h = z["Time"], z["CH1"], z["CH2"]
    dt = float(np.median(np.diff(t)))
    # With Vhigh sagged to ~3.28 V the fixed 2.5 V + 1.0 V hysteresis leaves
    # only 0.28 V of margin, so also measure at mid-amplitude. The difference
    # between the two offsets is a slew indicator: large = slow analog edges.
    vlo = float(np.percentile(v, 5))
    vhi = float(np.percentile(v, 95))
    thr_a = (vlo + vhi) / 2.0
    hyst_a = 0.2 * (vhi - vlo)
    hr, _ = edges(h)
    vr, vf = edges(v)
    vr_a, _ = edges(v, thr_a, hyst_a)
    print("VIDEO levels: p05=%.3f p95=%.3f  adaptive thr=%.3f hyst=%.3f"
          % (vlo, vhi, thr_a, hyst_a))
    if hr.size < 20:
        print("%s: too few HSYNC edges" % variant)
        return None

    guard = max(1, int(0.5e-6 / dt))
    rows = []
    for k in range(hr.size - 1):
        a, b = int(hr[k]), int(hr[k + 1])
        if b - a < 20:
            continue
        seg = v[a:b]
        high_us = float(np.count_nonzero(seg > THR)) * dt * 1e6
        rsel = vr[(vr >= a + guard) & (vr < b - guard)]
        fsel = vf[(vf >= a + guard) & (vf < b - guard)]
        first = float((rsel[0] - a) * dt * 1e6) if rsel.size else np.nan
        asel = vr_a[(vr_a >= a + guard) & (vr_a < b - guard)]
        first_a = float((asel[0] - a) * dt * 1e6) if asel.size else np.nan
        last = float((fsel[-1] - a) * dt * 1e6) if fsel.size else np.nan
        hi = seg[seg > THR]
        vhigh = float(np.median(hi)) if hi.size >= 10 else np.nan
        rows.append((k, first, last, high_us, vhigh, int(rsel.size), first_a))
    arr = np.array(rows, float)
    idx = arr[:, 0].astype(int)
    first, last, high_us, vhigh = arr[:, 1], arr[:, 2], arr[:, 3], arr[:, 4]
    first_a = arr[:, 6]

    blank = high_us < 1.0
    bruns = runs_of(blank)
    is_vblank = np.zeros(blank.size, bool)
    for a, b in bruns:
        if abs((b - a + 1) - VBLANK) <= 2:
            is_vblank[a:b + 1] = True
    keep = ~blank & ~is_vblank

    print()
    print("=" * 76)
    print("VARIANT %s   dt=%.3f ns  lines=%d  window=%.2f ms"
          % (variant, dt * 1e9, idx.size, t.size * dt * 1e3))
    print("=" * 76)
    print("vertical blanking runs: %s"
          % [b - a + 1 for a, b in bruns if abs((b - a + 1) - VBLANK) <= 2])
    odd = [b - a + 1 for a, b in bruns if abs((b - a + 1) - VBLANK) > 2]
    print("unexpected blank runs : %s   <- defect if non-empty" % odd)

    f = first[keep]
    ii = idx[keep]
    med = rolling_median(f, 31)
    dev = (f - med) * 1000.0
    ok = np.isfinite(dev)

    print("first_off us: median=%.4f min=%.4f max=%.4f  spread=%.1f ns"
          % (np.nanmedian(f), np.nanmin(f), np.nanmax(f),
             (np.nanmax(f) - np.nanmin(f)) * 1000.0))
    print("lit width us: median=%.4f min=%.4f max=%.4f"
          % (np.nanmedian(last[keep] - f), np.nanmin(last[keep] - f),
             np.nanmax(last[keep] - f)))
    slew = (first - first_a) * 1000.0
    print("slew indicator (ttl_off - mid_off): median=%.1f ns max=%.1f ns"
          % (np.nanmedian(slew), np.nanmax(np.abs(slew))))
    print("VIDEO Vhigh : median=%.3f min=%.3f max=%.3f"
          % (np.nanmedian(vhigh[keep]), np.nanmin(vhigh[keep]),
             np.nanmax(vhigh[keep])))

    print("lines beyond local median:")
    for th in (30.0, 50.0, 80.0, 100.0, 150.0, 200.0, 300.0):
        m = ok & (np.abs(dev) > th)
        rr = runs_of(m)
        longest = max((b - a + 1 for a, b in rr), default=0)
        print("  |dev| > %5.0f ns : count=%3d runs=%2d longest=%d"
              % (th, int(m.sum()), len(rr), longest))

    m = ok & (np.abs(dev) > thr_ns)
    rr = runs_of(m)
    if rr:
        print("bands at |dev| > %.0f ns:" % thr_ns)
        starts = []
        for a, b in rr[:24]:
            sl = slice(a, b + 1)
            print("  lines %4d..%-4d len=%2d  dev mean=%+7.1f max=%+7.1f ns"
                  % (ii[a], ii[b], b - a + 1,
                     np.mean(dev[sl]), np.max(np.abs(dev[sl]))))
            starts.append(ii[a])
        if len(starts) > 2:
            d = np.diff(starts)
            print("  band spacing: median=%.2f lines  (1 ms = %.3f lines)"
                  % (np.median(d), 1000.0 / HSYNC_US))
    else:
        print("no bands above %.0f ns" % thr_ns)

    return {"variant": variant, "dev": dev, "idx": ii,
            "first": f, "vhigh": vhigh[keep]}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--thr", type=float, default=60.0)
    ap.add_argument("--variants", default="A,B")
    a = ap.parse_args()
    names = [s.strip().upper() for s in a.variants.split(",") if s.strip()]
    res = {}
    for v in names:
        r = analyze(v, a.thr)
        if r:
            res[v] = r
    if len(res) < 2:
        return
    base = names[0]
    print()
    print("=" * 76)
    print("spread / max deviation, ns   (baseline %s)" % base)
    print("=" * 76)
    print("%-6s %12s %12s %12s %12s" % ("var", "spread", "dev_std", "dev_max", "Vhigh"))
    for v in names:
        if v not in res:
            continue
        r = res[v]
        print("%-6s %12.1f %12.1f %12.1f %12.3f"
              % (v,
                 (np.nanmax(r["first"]) - np.nanmin(r["first"])) * 1e3,
                 np.nanstd(r["dev"]),
                 np.nanmax(np.abs(r["dev"])),
                 np.nanmedian(r["vhigh"])))


if __name__ == "__main__":
    main()