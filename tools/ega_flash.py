#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ega_flash.py - transport for the EGA unified PROGRAM FLASH mode (USB CDC).

Protocol, byte-compatible with the legacy UART flasher:
  'I'      -> 3 bytes JEDEC ID
  'S'+u32  -> announce transfer size (on-screen bar shows file progress)
  'C'      -> 'O' then 'D'   (reset address)
  'W'+256B -> 'K' ok, 'E' erase/program failure
  'R'      -> 256 bytes, address += 256
  'P'      -> 'O', 2 bytes wash/stats, 'K'
  'T'      -> 8 bytes erase self-test on sector 0xF00000
  'U'      -> 8 bytes trace of the last erase inside the write flow

Hard-won rules encoded here, do not "simplify" them away:
  * Read timeout is set ONCE at open. Assigning ser.timeout per read calls
    _reconfigure_port() -> SET_LINE_CODING on Windows CDC, tens of ms each.
    That single mistake turned 378 KB/s into 3.6 KB/s.
  * write_timeout must be set, otherwise ser.write can block forever.
  * 'R' commands are pipelined; batch 8 matches the device TX queue depth.
  * Opening at 31337 baud asks the firmware to enter PROGRAM FLASH. Honoured
    only from the root menu; elsewhere the request stays armed until return.
"""

import struct
import time

import serial
import serial.tools.list_ports

CHUNK = 256
MAGIC_BAUD = 31337
IO_TIMEOUT = 5.0
WRITE_TIMEOUT = 5.0
ST_VID_PID = (0x0483, 0x5740)

KIB = 1024
MIB = 1024 * 1024

CAP_MB = {0x15: 2, 0x16: 4, 0x17: 8, 0x18: 16}
CAP_NAME = {
    0x15: "W25Q16 (2 MB)",
    0x16: "W25Q32 (4 MB)",
    0x17: "W25Q64 (8 MB)",
    0x18: "W25Q128 (16 MB)",
}


class EgaFlashError(Exception):
    pass


class EgaNotInMode(EgaFlashError):
    pass


class EgaLinkLost(EgaFlashError):
    pass


class EgaProtocolError(EgaFlashError):
    pass


def list_ports():
    out = []
    for p in serial.tools.list_ports.comports():
        out.append({
            "device": p.device,
            "vid": p.vid,
            "pid": p.pid,
            "description": p.description,
            "is_ega": (p.vid, p.pid) == ST_VID_PID,
        })
    return out


def find_port():
    cands = [p["device"] for p in list_ports() if p["is_ega"]]
    if len(cands) == 1:
        return cands[0]
    if not cands:
        raise EgaFlashError("STM32 CDC not found. Is the board powered and enumerated?")
    raise EgaFlashError("several STM32 CDC ports, specify one: %s" % ", ".join(cands))


class EgaFlash:
    """One session against a device already in (or entering) PROGRAM FLASH."""

    def __init__(self, port, baud=MAGIC_BAUD, batch=8, log=None):
        self.port_name = port
        self.batch = max(1, min(8, batch))
        self._log = log or (lambda s: None)
        self.chip = None

        try:
            self.ser = serial.Serial(port, baud,
                                     timeout=IO_TIMEOUT,
                                     write_timeout=WRITE_TIMEOUT)
        except serial.SerialException as e:
            raise EgaFlashError("cannot open %s: %s" % (port, e))

        time.sleep(0.3)
        self.ser.reset_input_buffer()
        self.ser.reset_output_buffer()

    def close(self):
        try:
            self.ser.close()
        except Exception:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
        return False

    # ---------------- low level ----------------

    def _send(self, payload):
        try:
            self.ser.write(payload)
            self.ser.flush()
        except serial.SerialException as e:
            raise EgaLinkLost(str(e))

    def _read(self, n):
        try:
            buf = self.ser.read(n)
        except serial.SerialException as e:
            raise EgaLinkLost(str(e))
        if len(buf) != n:
            raise EgaProtocolError("expected %d bytes, got %d (%r)" % (n, len(buf), buf))
        return buf

    # ---------------- commands ----------------

    def probe(self):
        self.ser.reset_input_buffer()
        self._send(b'I')
        try:
            r = self.ser.read(3)
        except serial.SerialException as e:
            raise EgaLinkLost(str(e))

        if len(r) != 3:
            raise EgaNotInMode(
                "no reply to 'I'. The device is not in PROGRAM FLASH.\n"
                "At 31337 baud it enters by itself, but only from the root menu\n"
                "(PA1 must be LOW). Reflashing resets it to the root menu."
            )

        mfr, typ, cap = r[0], r[1], r[2]
        self.chip = {
            "mfr": mfr, "type": typ, "cap_id": cap,
            "name": CAP_NAME.get(cap, "UNKNOWN"),
            "bytes": CAP_MB.get(cap, 8) * MIB,
        }
        self._log("JEDEC %02X %02X %02X -> %s" % (mfr, typ, cap, self.chip["name"]))
        if mfr != 0xEF:
            self._log("WARNING: manufacturer is not Winbond")
        return self.chip

    def _need_chip(self):
        if self.chip is None:
            self.probe()
        return self.chip

    def set_expected(self, size):
        """Tell the firmware the transfer size so its bar shows file progress."""
        self._send(b'S' + struct.pack('<I', size))

    def reset_address(self):
        self.ser.reset_input_buffer()
        self._send(b'C')
        if self._read(1) != b'O':
            raise EgaProtocolError("no 'O' after 'C'")
        if self._read(1) != b'D':
            raise EgaProtocolError("no 'D' after 'O'")

    def _read_stream(self, total, sink, progress):
        """Pipelined sequential read from address 0. sink(offset, bytes)."""
        self.set_expected(total)
        addr = 0
        t0 = time.time()
        while addr < total:
            n = self.batch
            if addr + n * CHUNK > total:
                n = (total - addr + CHUNK - 1) // CHUNK

            self._send(b'R' * n)
            got = self._read(n * CHUNK)

            for k in range(n):
                off = addr + k * CHUNK
                take = min(CHUNK, total - off)
                sink(off, got[k * CHUNK:k * CHUNK + take])

            addr += n * CHUNK
            if progress:
                progress(min(addr, total), total, time.time() - t0)

    def dump(self, size, sink, progress=None):
        chip = self._need_chip()
        if size is None or size <= 0 or size > chip["bytes"]:
            size = chip["bytes"]
        self.reset_address()
        self._read_stream(size, sink, progress)
        return size

    def verify(self, data, progress=None):
        self._need_chip()
        total = len(data)
        self.reset_address()
        state = {"errors": 0, "first": -1}

        def sink(off, got):
            want = data[off:off + len(got)]
            for i in range(len(got)):
                if want[i] != got[i]:
                    state["errors"] += 1
                    if state["first"] < 0:
                        state["first"] = off + i

        self._read_stream(total, sink, progress)
        return state["errors"], state["first"]

    def write(self, data, progress=None):
        chip = self._need_chip()
        total = len(data)
        if total > chip["bytes"]:
            raise EgaFlashError("file %d bytes exceeds chip %d bytes"
                                % (total, chip["bytes"]))

        self.set_expected(total)
        self.reset_address()
        t0 = time.time()
        addr = 0
        while addr < total:
            chunk = data[addr:addr + CHUNK]
            if len(chunk) < CHUNK:
                chunk += b'\x00' * (CHUNK - len(chunk))

            self._send(b'W' + chunk)
            ack = self._read(1)
            if ack == b'E':
                raise EgaProtocolError(
                    "device reported erase/program failure at %d" % addr)
            if ack != b'K':
                raise EgaProtocolError("bad ack at %d: %r" % (addr, ack))

            addr += CHUNK
            if progress:
                progress(addr, total, time.time() - t0)
        return addr

    def patch(self, wash, stats):
        self._need_chip()
        self.ser.reset_input_buffer()
        self._send(b'P')
        if self._read(1) != b'O':
            raise EgaProtocolError("no 'O' after 'P'")
        self._send(bytes([wash & 1, stats & 1]))
        if self._read(1) != b'K':
            raise EgaProtocolError("no 'K' after patch data")

    def selftest(self):
        self._need_chip()
        self.ser.reset_input_buffer()
        self._send(b'T')
        r = self._read(8)
        return {
            "sr_before": r[0],
            "sr_wren": r[1],
            "sr_cmd": r[2],
            "sr_wait": r[3],
            "readback": bytes(r[4:8]),
            "wel": (r[1] >> 1) & 1,
            "busy_after_cmd": r[2] & 1,
            "erased": bytes(r[4:8]) == b'\xff\xff\xff\xff',
        }

    def erase_trace(self):
        self._need_chip()
        self.ser.reset_input_buffer()
        self._send(b'U')
        r = self._read(8)
        return {
            "sr_before": r[0],
            "sr_wren": r[1],
            "sr_cmd": r[2],
            "sr_wait": r[3],
            "readback": bytes(r[4:8]),
            "wel": (r[1] >> 1) & 1,
            "erased": bytes(r[4:8]) == b'\xff\xff\xff\xff',
        }