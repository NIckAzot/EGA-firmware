#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
check_isr_align.py - fail the build if the TIM4 active-path branch lands in
the bad half of a 128-bit flash line.

Measured on hardware, paused white frame, dt = 6.4 ns, six padding variants:

  pad  entry%16  trampoline%16  max dev ns  bands  verdict
    0      0           8           70.4       5     BAD
   16      0           8           64.0       6     BAD
   12     12          12           64.0       3     BAD
    4      4           4           19.2       0     good
   20      4           4           25.6       0     good
    8      8           0           12.8       0     best

Rule: trampoline offset mod 16 in {0,4} is clean, {8,12} shows a 64..70 ns
line displacement, visible as ~16 bands per frame drifting upward. The
trampoline is 4 bytes and never straddles a line, so it is the position
within the line that matters, not a crossing.

The active path is reached by "bcc.w <tail>" for every visible line; the tail
holds "movs r1,#128; b.n back to the BSRR store". That branch target is what
this script measures.

This is a GUARD, not a fix. It only prevents shipping a build that landed in
the known-bad half. Durable cure: timer+DMA scanout, see
EGA_POST_RELEASE_IDEAS.md.
"""

import glob
import os
import re
import shutil
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ELF = os.path.join(REPO, ".pio", "build", "ega_unified", "firmware.elf")
# The rule is "second half of the 128-bit line", not a list of seen residues.
# Function alignment is 4 at -Os, so only 0/4/8/12 occur today, but a future
# alignment change must not slip an untested residue past the guard.
# The determinant is the ENTRY alignment, not the branch target.
#
# Mechanism: the 10-nop delay block sits at ISR+0x150, and 0x150 mod 16 = 0,
# so its position inside the 128-bit flash line equals entry mod 16. The line
# boundary falls after the 8th / 6th / 4th / 2nd nop for entry 0 / 4 / 8 / 12.
#
# All nine hardware measurements agree:
#   entry 0   A 70.4, P16 64.0, (0,8) 5 bands      BAD
#   entry 4   P4 19.2, C 25.6                    good
#   entry 8   B 12.8, (8,0) no bands twice       good
#   entry 12  P12 64.0, (12,4) 45..64 ns 5 bands BAD
#
# The older target-only rule fitted the six sampled builds by coincidence:
# target correlated with entry there. It broke on (12,4), where target 4 looks
# clean but entry 12 is not. C had target 12 and was clean - entry 4.
GOOD_ENTRY = {4, 8}
BAD_ENTRY = {0, 12}


def find_tool(exe):
    w = shutil.which(exe)
    if w:
        return w
    for root in (r"C:\.platformio", os.path.expandvars(r"%USERPROFILE%\.platformio")):
        hits = glob.glob(os.path.join(root, "packages",
                                      "toolchain-gccarmnoneeabi*", "bin", exe))
        if hits:
            return hits[0]
    sys.exit("not found: " + exe)


def run(cmd):
    p = subprocess.run(cmd, capture_output=True, encoding="utf-8", errors="replace")
    return (p.stdout or "") + (p.stderr or "")


def main():
    if not os.path.isfile(ELF):
        sys.exit("ELF not found: %s" % ELF)

    nm = find_tool("arm-none-eabi-nm.exe")
    objdump = find_tool("arm-none-eabi-objdump.exe")

    addr = size = None
    for line in run([nm, "-S", ELF]).splitlines():
        p = line.split()
        if len(p) >= 4 and p[-1] == "TIM4_IRQHandler":
            addr, size = int(p[0], 16), int(p[1], 16)
            break
    if addr is None:
        sys.exit("TIM4_IRQHandler not in symbol table")

    asm = run([objdump, "-d",
               "--start-address=0x%x" % addr,
               "--stop-address=0x%x" % (addr + size), ELF])
    m = re.search(r"\bbcc\.w\s+([0-9a-f]{7,8})", asm)
    if not m:
        sys.exit("active-path branch (bcc.w) not found in ISR disassembly")
    tgt = int(m.group(1), 16)
    off = tgt % 16

    print("TIM4_IRQHandler 0x%08x size %d, entry mod16 = %d" % (addr, size, addr % 16))
    print("active-path branch target 0x%08x, offset mod16 = %d" % (tgt, off))

    entry = addr % 16
    allow_untested = "--allow-untested" in sys.argv

    if entry in BAD_ENTRY:
        print("FAIL: entry mod16 = %d is a measured-bad slot." % entry)
        print("      45..70 ns line displacement, visible drifting bands.")
        print("      Sweep padding: ab_scanlines.py P0|P4|P8|P12|P16")
        sys.exit(1)

    if entry in GOOD_ENTRY:
        print("OK: entry mod16 = %d is a measured-good slot (target %d)" % (entry, off))
        return

    print("FAIL: entry mod16 = %d has never been measured." % entry)
    print("      Measure a paused white frame, or sweep padding.")
    print("      Override for a diagnostic build: --allow-untested")
    if not allow_untested:
        sys.exit(1)
    print("      --allow-untested given: continuing, NOT a release build")


if __name__ == "__main__":
    main()