#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ab_scanlines.py - deterministic A/B for the scanline observation.

  A: no spacer in the sdio_wait_cmd poll loop
  B: 12 __NOP() spacer present

Removes human error from the loop: patches the source itself, builds,
hashes the flashed image, uploads, and aborts unless OpenOCD reports
readback verification. Records text size and symbol addresses so a code
layout change can be proven or ruled out instead of assumed.

Usage:
    python tools\\ab_scanlines.py A
    python tools\\ab_scanlines.py B
"""

import hashlib
import os
import re
import shutil
import subprocess
import sys
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(REPO, "src", "EGA_Unified", "sdio", "sdio_driver.c")
ELF = os.path.join(REPO, ".pio", "build", "ega_unified", "firmware.elf")
BIN = os.path.join(REPO, ".pio", "build", "ega_unified", "firmware_ab.bin")
REPORT_DIR = os.path.join(REPO, "tools", "ab_reports")

SPACER_CODE = b"        for (uint32_t k = 0; k < 12u; k++) { __NOP(); }"
# Second loop with a different counter so -Os cannot merge the two into one.
SPACER2_CODE = b"        for (uint32_t q = 0; q < 7u; q++) { __NOP(); }"
ANCHOR_CODE = b"    } while ((DWT->CYCCNT - start) < budget);"
REPEAT = {"A": 0, "B": 1, "C": 2}
# Exact byte padding: ".rept K" emits K nops = 2K bytes, assembler-level,
# so the size does not depend on how -Os chooses to encode a loop.
PAD_ASM = b'        __asm volatile (".rept %d\\n\\tnop\\n\\t.endr");'


def find_tool(glob_pat, exe):
    import glob
    for root in (r"C:\.platformio", os.path.expandvars(r"%USERPROFILE%\.platformio")):
        hits = glob.glob(os.path.join(root, "packages", glob_pat, "bin", exe))
        if hits:
            return hits[0]
    raise SystemExit("not found: " + exe)


def find_pio():
    cands = [shutil.which("pio"),
             r"C:\.platformio\penv\Scripts\pio.exe",
             os.path.expandvars(r"%USERPROFILE%\.platformio\penv\Scripts\pio.exe")]
    for c in cands:
        if c and os.path.isfile(c):
            return c
    raise SystemExit("pio not found; run from the VSCode terminal")


def patch(variant):
    raw = open(SRC, "rb").read()
    nl = b"\r\n" if b"\r\n" in raw else b"\n"
    spacer = SPACER_CODE + nl
    anchor = ANCHOR_CODE + nl

    if raw.count(anchor) != 1:
        raise SystemExit("anchor count = %d, expected 1" % raw.count(anchor))

    spacer2 = SPACER2_CODE + nl
    import re as _re
    stripped = raw.replace(spacer, b"").replace(spacer2, b"")
    stripped = _re.sub(rb'        __asm volatile \("\.rept \d+\\n\\tnop\\n\\t\.endr"\);'
                       + rb'\r?\n', b"", stripped)
    if variant.startswith("P"):
        nbytes = int(variant[1:])
        if nbytes % 2:
            raise SystemExit("pad must be even")
        block = (PAD_ASM % (nbytes // 2)) + nl if nbytes else b""
    else:
        n = REPEAT[variant]
        block = (spacer if n >= 1 else b"") + (spacer2 if n >= 2 else b"")
    out = stripped.replace(anchor, block + anchor)

    if out != raw:
        open(SRC, "wb").write(out)
    present = spacer in out
    print("spacer present:", present)
    return present


def run(cmd, cwd=REPO):
    p = subprocess.run(cmd, cwd=cwd, capture_output=True, encoding="utf-8",
                       errors="replace")
    return p.returncode, (p.stdout or "") + (p.stderr or "")


def main():
    import re as _re
    if len(sys.argv) != 2 or not _re.fullmatch(r"[ABC]|P\d+", sys.argv[1].upper()):
        raise SystemExit("usage: ab_scanlines.py A|B|C|P<even bytes>")
    variant = sys.argv[1].upper()

    os.makedirs(REPORT_DIR, exist_ok=True)
    present = patch(variant)

    pio = find_pio()
    objcopy = find_tool("toolchain-gccarmnoneeabi*", "arm-none-eabi-objcopy.exe")
    nm = find_tool("toolchain-gccarmnoneeabi*", "arm-none-eabi-nm.exe")

    print("building...")
    rc, out = run([pio, "run", "-e", "ega_unified", "-t", "size"])
    if rc != 0:
        print(out)
        raise SystemExit("build failed")
    m = re.search(r"^\s*(\d+)\s+(\d+)\s+(\d+)\s+(\d+)", out, re.M)
    text, data, bss = (m.group(1), m.group(2), m.group(3)) if m else ("?", "?", "?")
    print("text=%s data=%s bss=%s" % (text, data, bss))

    rc, out = run([objcopy, "-O", "binary", ELF, BIN])
    if rc != 0:
        raise SystemExit("objcopy failed: " + out)
    sha = hashlib.sha256(open(BIN, "rb").read()).hexdigest()
    size = os.path.getsize(BIN)
    print("image sha256:", sha)
    print("image bytes :", size)

    rc, out = run([nm, ELF])
    syms = {}
    for line in out.splitlines():
        for name in ("TIM4_IRQHandler", "SD_Init", "sdio_wait_cmd"):
            if name in line:
                syms[line.split()[-1]] = line.split()[0]
    for k in sorted(syms):
        print("  %-32s %s" % (k, syms[k]))
    shutil.copy2(ELF, os.path.join(REPORT_DIR, "variant_%s.elf" % variant))
    objdump = find_tool("toolchain-gccarmnoneeabi*", "arm-none-eabi-objdump.exe")
    rc, out = run([nm, "-S", ELF])
    isr_addr = isr_size = None
    for line in out.splitlines():
        p = line.split()
        if len(p) >= 4 and p[-1] == "TIM4_IRQHandler":
            isr_addr = int(p[0], 16)
            isr_size = int(p[1], 16)
    if isr_addr:
        rc, asm = run([objdump, "-d",
                       "--start-address=0x%x" % isr_addr,
                       "--stop-address=0x%x" % (isr_addr + isr_size), ELF])
        with open(os.path.join(REPORT_DIR, "variant_%s_isr.asm" % variant),
                  "w", encoding="utf-8") as f:
            f.write(asm)
        print("ISR at 0x%08x size %d, mod16=%d, asm saved"
              % (isr_addr, isr_size, isr_addr % 16))

    print("uploading...")
    rc, out = run([pio, "run", "-e", "ega_unified", "-t", "upload"])
    verified = "Verified OK" in out
    if rc != 0 or not verified:
        print(out)
        raise SystemExit("upload not verified, aborting")
    print("upload verified OK")

    path = os.path.join(REPORT_DIR, "variant_%s.txt" % variant)
    with open(path, "w", encoding="utf-8") as f:
        f.write("variant      : %s\n" % variant)
        f.write("spacer       : %s\n" % present)
        f.write("when         : %s\n" % time.strftime("%Y-%m-%d %H:%M:%S"))
        f.write("sha256       : %s\n" % sha)
        f.write("bytes        : %d\n" % size)
        f.write("text/data/bss: %s / %s / %s\n" % (text, data, bss))
        f.write("verified     : %s\n" % verified)
        for k in sorted(syms):
            f.write("sym %-28s %s\n" % (k, syms[k]))
    print("report:", path)
    print()
    print("Board is now running variant %s." % variant)
    print("Set the white pause frame, then capture the scope trace.")


if __name__ == "__main__":
    main()