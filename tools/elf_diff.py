#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
elf_diff.py - what actually differs between firmware variants.

Answers three questions the scope cannot:
  1. Did any function change SIZE, or did everything only move?
  2. Is the ISR instruction stream identical after stripping addresses?
     If yes, only placement differs. If no, the compiler emitted other code.
  3. Where do the sections sit, and did the literal pool move relative to code?

Usage:
    python tools\\elf_diff.py --variants A,B,C
"""

import argparse
import os
import re
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
REPORTS = os.path.join(HERE, "ab_reports")


def find_tool(exe):
    import glob
    import shutil
    w = shutil.which(exe)
    if w:
        return w
    for root in (r"C:\.platformio", os.path.expandvars(r"%USERPROFILE%\.platformio")):
        hits = glob.glob(os.path.join(root, "packages", "toolchain-gccarmnoneeabi*",
                                      "bin", exe))
        if hits:
            return hits[0]
    raise SystemExit("not found: " + exe)


def run(cmd):
    p = subprocess.run(cmd, capture_output=True, encoding="utf-8", errors="replace")
    return (p.stdout or "") + (p.stderr or "")


def sections(elf, objdump):
    out = run([objdump, "-h", elf])
    rows = {}
    for line in out.splitlines():
        m = re.match(r"^\s*\d+\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)",
                     line)
        if m:
            rows[m.group(1)] = (int(m.group(2), 16), int(m.group(3), 16),
                                int(m.group(5), 16))
    return rows


def symbols(elf, nm):
    out = run([nm, "-S", "--size-sort", elf])
    rows = {}
    for line in out.splitlines():
        p = line.split()
        if len(p) >= 4:
            try:
                rows[p[3]] = (int(p[0], 16), int(p[1], 16))
            except ValueError:
                pass
    return rows


def norm_asm(path):
    """Instruction stream with absolute addresses removed."""
    out = []
    for line in open(path, "r", encoding="utf-8", errors="replace"):
        m = re.match(r"^\s*([0-9a-f]+):\s+([0-9a-f ]+)\s+(.*)$", line)
        if not m:
            continue
        rest = m.group(3)
        rest = re.sub(r"\b[0-9a-f]{7,8}\b", "<ADDR>", rest)
        rest = re.sub(r"\s+", " ", rest).strip()
        out.append(rest)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--variants", default="A,B,C")
    a = ap.parse_args()
    names = [s.strip().upper() for s in a.variants.split(",") if s.strip()]

    objdump = find_tool("arm-none-eabi-objdump.exe")
    nm = find_tool("arm-none-eabi-nm.exe")

    data = {}
    for v in names:
        elf = os.path.join(REPORTS, "variant_%s.elf" % v)
        asm = os.path.join(REPORTS, "variant_%s_isr.asm" % v)
        if not os.path.isfile(elf):
            print("skip %s: no ELF (run ab_scanlines.py %s)" % (v, v))
            continue
        data[v] = {
            "sec": sections(elf, objdump),
            "sym": symbols(elf, nm),
            "asm": norm_asm(asm) if os.path.isfile(asm) else None,
        }

    if len(data) < 2:
        raise SystemExit("need at least two variants with saved ELF")

    base = [v for v in names if v in data][0]

    print()
    print("=" * 78)
    print("SECTIONS  (size, VMA)")
    print("=" * 78)
    keys = sorted({k for d in data.values() for k in d["sec"]})
    for k in keys:
        cells = []
        for v in names:
            if v not in data:
                continue
            s = data[v]["sec"].get(k)
            cells.append("%s=%d@%08x" % (v, s[0], s[1]) if s else "%s=-" % v)
        print("  %-16s %s" % (k, "  ".join(cells)))

    print()
    print("=" * 78)
    print("FUNCTIONS WHOSE SIZE CHANGED  (baseline %s)" % base)
    print("=" * 78)
    bs = data[base]["sym"]
    any_size = False
    for v in names:
        if v == base or v not in data:
            continue
        cs = data[v]["sym"]
        for name in sorted(set(bs) & set(cs)):
            if bs[name][1] != cs[name][1]:
                print("  %-40s %s=%d  %s=%d" % (name, base, bs[name][1], v, cs[name][1]))
                any_size = True
    if not any_size:
        print("  none: every common function has identical size")
        print("  -> the variants differ only in placement, not in generated code")

    print()
    print("=" * 78)
    print("ISR INSTRUCTION STREAM  (addresses stripped)")
    print("=" * 78)
    ba = data[base]["asm"]
    for v in names:
        if v == base or v not in data:
            continue
        ca = data[v]["asm"]
        if ba is None or ca is None:
            print("  %s: asm missing" % v)
            continue
        if ba == ca:
            print("  %s vs %s: IDENTICAL (%d instructions)" % (v, base, len(ba)))
            continue
        print("  %s vs %s: DIFFERENT" % (v, base))
        n = max(len(ba), len(ca))
        shown = 0
        for i in range(n):
            x = ba[i] if i < len(ba) else "<none>"
            y = ca[i] if i < len(ca) else "<none>"
            if x != y:
                print("    [%3d] %s: %s" % (i, base, x))
                print("          %s: %s" % (v, y))
                shown += 1
                if shown >= 20:
                    print("    ... more differences omitted")
                    break

    print()
    print("=" * 78)
    print("ISR ENTRY AND ACTIVE-PATH TARGET")
    print("=" * 78)
    for v in names:
        if v not in data:
            continue
        s = data[v]["sym"].get("TIM4_IRQHandler")
        if not s:
            continue
        addr, size = s
        tgt = None
        asm = os.path.join(REPORTS, "variant_%s_isr.asm" % v)
        if os.path.isfile(asm):
            for line in open(asm, "r", encoding="utf-8", errors="replace"):
                m = re.search(r"\bbcc\.w\s+([0-9a-f]{7,8})", line)
                if m:
                    tgt = int(m.group(1), 16)
                    break
        print("  %s: entry %08x mod16=%2d  size=%d  target=%s mod16=%s"
              % (v, addr, addr % 16, size,
                 ("%08x" % tgt) if tgt else "n/a",
                 ("%2d" % (tgt % 16)) if tgt else "n/a"))


if __name__ == "__main__":
    main()