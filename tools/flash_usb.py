#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
flash_usb.py - CLI over ega_flash.EgaFlash.

  list
  id
  dump   OUT.bin [--size N]
  write  IN.bin
  verify IN.bin
  patch  [--wash 0 --stats 0]
  selftest
  erasedbg
"""

import argparse
import hashlib
import os
import sys
import time

from ega_flash import (EgaFlash, EgaFlashError, EgaNotInMode, EgaLinkLost,
                       EgaProtocolError, MAGIC_BAUD, list_ports, find_port)


def say(m):
    print(m, flush=True)


def mk_progress(label):
    def p(done, total, el):
        pct = 100.0 * done / total if total else 100.0
        rate = done / el / 1024.0 if el > 0 else 0.0
        eta = (total - done) / (done / el) if el > 0 and done else 0.0
        sys.stdout.write("\r%s %6.2f%%  %9d / %d B  %7.1f KB/s  eta %4.0f s"
                         % (label, pct, done, total, rate, eta))
        sys.stdout.flush()
    return p


def end_progress():
    print(flush=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port")
    ap.add_argument("--baud", type=int, default=MAGIC_BAUD)
    ap.add_argument("--batch", type=int, default=8)
    ap.add_argument("cmd", choices=["list", "id", "dump", "write",
                                    "verify", "patch", "selftest", "erasedbg"])
    ap.add_argument("file", nargs="?")
    ap.add_argument("--size", type=int, default=0)
    ap.add_argument("--wash", type=int, default=0)
    ap.add_argument("--stats", type=int, default=0)
    a = ap.parse_args()

    if a.cmd == "list":
        for p in list_ports():
            tag = "  <-- STM32 CDC" if p["is_ega"] else ""
            vid = "%04X" % p["vid"] if p["vid"] is not None else "----"
            pid = "%04X" % p["pid"] if p["pid"] is not None else "----"
            say("%-8s %s:%s  %s%s" % (p["device"], vid, pid, p["description"], tag))
        return

    port = a.port or find_port()

    with EgaFlash(port, baud=a.baud, batch=a.batch, log=say) as dev:
        if a.cmd == "id":
            dev.probe()

        elif a.cmd == "dump":
            if not a.file:
                sys.exit("dump needs an output file")
            d = os.path.dirname(os.path.abspath(a.file))
            if d:
                os.makedirs(d, exist_ok=True)
            h = hashlib.sha256()
            with open(a.file, "wb") as f:
                def sink(off, data):
                    f.write(data)
                    h.update(data)
                say("dumping to %s" % a.file)
                n = dev.dump(a.size, sink, mk_progress("dump  "))
            end_progress()
            say("%d bytes, sha256 %s" % (n, h.hexdigest()))

        elif a.cmd == "write":
            if not a.file:
                sys.exit("write needs a file")
            data = open(a.file, "rb").read()
            say("writing %s (%d bytes)" % (a.file, len(data)))
            t0 = time.time()
            dev.write(data, mk_progress("write "))
            end_progress()
            say("done in %.1f s" % (time.time() - t0))

        elif a.cmd == "verify":
            if not a.file:
                sys.exit("verify needs a file")
            data = open(a.file, "rb").read()
            say("verifying %d bytes" % len(data))
            t0 = time.time()
            errors, first = dev.verify(data, mk_progress("verify"))
            end_progress()
            if errors == 0:
                say("OK: all %d bytes match (%.1f s)" % (len(data), time.time() - t0))
            else:
                say("FAIL: %d mismatches, first at %d" % (errors, first))
                sys.exit(1)

        elif a.cmd == "patch":
            dev.patch(a.wash, a.stats)
            say("patched wash=%d stats=%d (firmware ignores both)" % (a.wash, a.stats))

        elif a.cmd == "selftest":
            r = dev.selftest()
            say("SR1 before WREN : %02X" % r["sr_before"])
            say("SR1 after  WREN : %02X  WEL=%d" % (r["sr_wren"], r["wel"]))
            say("SR1 after  0x20 : %02X  BUSY=%d" % (r["sr_cmd"], r["busy_after_cmd"]))
            say("SR1 after wait  : %02X" % r["sr_wait"])
            say("readback        : %s" % r["readback"].hex())
            say("OK" if r["erased"] else "FAIL: sector not erased")
            if not r["erased"]:
                sys.exit(1)

        elif a.cmd == "erasedbg":
            r = dev.erase_trace()
            say("last erase in the write flow:")
            say("  SR1 before WREN : %02X" % r["sr_before"])
            say("  SR1 after  WREN : %02X  WEL=%d" % (r["sr_wren"], r["wel"]))
            say("  SR1 after  0x20 : %02X" % r["sr_cmd"])
            say("  SR1 after wait  : %02X" % r["sr_wait"])
            say("  readback        : %s" % r["readback"].hex())
            say("  -> erased" if r["erased"] else "  -> NOT erased")


if __name__ == "__main__":
    try:
        main()
    except EgaNotInMode as e:
        say(str(e))
        sys.exit(4)
    except EgaLinkLost as e:
        end_progress()
        say("USB link lost: %s" % e)
        sys.exit(2)
    except EgaProtocolError as e:
        end_progress()
        say("protocol error: %s" % e)
        sys.exit(3)
    except EgaFlashError as e:
        say(str(e))
        sys.exit(5)
    except KeyboardInterrupt:
        end_progress()
        say("interrupted")
        sys.exit(130)