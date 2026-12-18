#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ega_analyze.py - structural analysis and frame decoding for EGA .bin files.

No tkinter, no serial. Usable from CLI.

Checks:
  header magic, frame count, audio_start consistency
  index[0] == HEADER_SIZE + frames*4      (the bug that produced garbage video)
  index monotonic non-decreasing
  every frame: tile ids in range, mask != 0, 0xFFFF terminator,
  and the frame ends EXACTLY where the next one begins

Decoding accumulates deltas from frame 0, with a cache so stepping forward
is cheap.
"""

import os
import struct

from ega_convert import (WIDTH, HEIGHT, FRAME_SIZE_BYTES, ROW_SIZE,
                         TILES_X, TILES_Y, TOTAL_TILES, HEADER_SIZE,
                         FORMAT_MAGIC, FORMAT_MAGIC_HQ)


class AnalyzeError(Exception):
    pass


class Cancelled(Exception):
    pass


def read_header(path):
    with open(path, "rb") as f:
        raw = f.read(HEADER_SIZE)
    if len(raw) < HEADER_SIZE:
        raise AnalyzeError("файл короче заголовка")

    magic, = struct.unpack_from("<I", raw, 0)
    title = raw[4:16].split(b"\0")[0].decode("ascii", errors="replace")
    frames, audio_start, samples = struct.unpack_from("<III", raw, 16)
    wash, stats, q_flags, pad = struct.unpack_from("<BBBB", raw, 28)

    if magic == FORMAT_MAGIC:
        profile = "FLASH (ADPCM 8 kHz)"
    elif magic == FORMAT_MAGIC_HQ:
        profile = "SD HQ (PCM16 48 kHz)"
    else:
        profile = "НЕИЗВЕСТНЫЙ"

    return {
        "magic": magic, "profile": profile, "title": title,
        "frames": frames, "audio_start": audio_start, "samples": samples,
        "wash": wash, "stats": stats, "q_flags": q_flags,
        "size": os.path.getsize(path),
    }


def read_index(path, hdr):
    n = hdr["frames"]
    if n <= 0 or n > 200000:
        raise AnalyzeError("подозрительное число кадров: %d" % n)
    with open(path, "rb") as f:
        f.seek(HEADER_SIZE)
        raw = f.read(n * 4)
    if len(raw) != n * 4:
        raise AnalyzeError("индекс обрезан")
    return list(struct.unpack("<%dI" % n, raw))


def analyze(path, deep=True, progress=None, cancel=None):
    hdr = read_header(path)
    idx = read_index(path, hdr)
    n = hdr["frames"]
    issues = []

    expect_first = HEADER_SIZE + n * 4
    if idx[0] != expect_first:
        issues.append("index[0] = %d, ожидалось %d (адреса кадров сдвинуты)"
                      % (idx[0], expect_first))

    for i in range(n - 1):
        if idx[i] > idx[i + 1]:
            issues.append("индекс не монотонен на кадре %d" % i)
            break

    expect_audio = HEADER_SIZE + n * 4 + (idx[-1] - idx[0]) if n else 0
    # last frame size is unknown until parsed; use audio_start as the bound
    if hdr["audio_start"] <= idx[-1]:
        issues.append("audio_start %d не больше последнего адреса %d"
                      % (hdr["audio_start"], idx[-1]))

    if hdr["size"] < hdr["audio_start"]:
        issues.append("файл короче audio_start")

    sizes = []
    for i in range(n):
        end = idx[i + 1] if i + 1 < n else hdr["audio_start"]
        sizes.append(end - idx[i])
    # Expected audio payload: ADPCM packs 2 samples per byte, PCM16 uses 2 bytes.
    if hdr["q_flags"] & 1:
        expect_audio = hdr["samples"] * 2
    else:
        expect_audio = hdr["samples"] // 2

    trailing = hdr["size"] - hdr["audio_start"] - expect_audio
    if trailing < -256:
        issues.append("аудио короче ожидаемого на %d байт" % (-trailing))

    stats = {
        "min_frame": min(sizes) if sizes else 0,
        "max_frame": max(sizes) if sizes else 0,
        "avg_frame": sum(sizes) / len(sizes) if sizes else 0,
        "empty_frames": sum(1 for s in sizes if s <= 2),
        "video_bytes": hdr["audio_start"] - expect_first,
        "audio_bytes": hdr["size"] - hdr["audio_start"],
        "expected_audio": expect_audio,
        "trailing": trailing,
    }

    if deep:
        with open(path, "rb") as f:
            data = f.read()
        for i in range(n):
            if cancel and cancel():
                raise Cancelled()
            pos = idx[i]
            end = idx[i + 1] if i + 1 < n else hdr["audio_start"]
            tiles = 0
            while True:
                if pos + 2 > end:
                    issues.append("кадр %d: обрыв перед индексом тайла" % i)
                    break
                ti, = struct.unpack_from("<H", data, pos)
                pos += 2
                if ti == 0xFFFF:
                    break
                if ti >= TOTAL_TILES:
                    issues.append("кадр %d: индекс тайла %d вне диапазона" % (i, ti))
                    break
                if pos >= end:
                    issues.append("кадр %d: обрыв перед маской" % i)
                    break
                mask = data[pos]
                pos += 1
                if mask == 0:
                    issues.append("кадр %d: пустая маска у тайла %d" % (i, ti))
                    break
                pos += bin(mask).count("1")
                tiles += 1
            else:
                continue
            if pos != end and not any(("кадр %d:" % i) in s for s in issues):
                issues.append("кадр %d: конец %d не совпадает со следующим %d"
                              % (i, pos, end))
            if i % 200 == 0 and progress:
                progress(100.0 * i / n, "кадр %d / %d" % (i, n))
        if progress:
            progress(100.0, "готово")

    return {"header": hdr, "index": idx, "stats": stats, "issues": issues}


class Decoder:
    """
    Delta accumulation with periodic snapshots.

    Without snapshots, stepping backwards means replaying from frame 0:
    ~6M operations for frame 6000, seconds of latency. Snapshots every
    SNAP_EVERY frames cost ~250 KB for a 6572-frame clip and make any
    frame reachable within at most SNAP_EVERY delta applications.
    """

    SNAP_EVERY = 256

    def __init__(self, path, hdr, idx, progress=None, cancel=None):
        self.path = path
        self.hdr = hdr
        self.idx = idx
        self.n = hdr["frames"]
        self._f = open(path, "rb")
        self.buf = bytearray(FRAME_SIZE_BYTES)
        self.at = -1
        self.snaps = {}
        self.last_tiles = 0
        self._build(progress, cancel)

    def close(self):
        try:
            self._f.close()
        except Exception:
            pass

    def _apply(self, i, buf):
        start = self.idx[i]
        end = self.idx[i + 1] if i + 1 < self.n else self.hdr["audio_start"]
        self._f.seek(start)
        blob = self._f.read(end - start)
        pos = 0
        tiles = 0
        while pos + 2 <= len(blob):
            ti, = struct.unpack_from("<H", blob, pos)
            pos += 2
            if ti == 0xFFFF:
                break
            mask = blob[pos]
            pos += 1
            tx = ti % TILES_X
            ty = ti // TILES_X
            base = ty * 8 * ROW_SIZE
            for r in range(8):
                if mask & (1 << r):
                    buf[base + r * ROW_SIZE + tx] = blob[pos]
                    pos += 1
            tiles += 1
        return tiles

    def _build(self, progress, cancel):
        buf = bytearray(FRAME_SIZE_BYTES)
        for i in range(self.n):
            if cancel and cancel():
                raise Cancelled()
            self._apply(i, buf)
            if (i + 1) % self.SNAP_EVERY == 0:
                self.snaps[i] = bytes(buf)
            if progress and i % 200 == 0:
                progress(100.0 * i / self.n, "снимки: кадр %d / %d" % (i, self.n))
        self.buf = buf
        self.at = self.n - 1
        if progress:
            progress(100.0, "снимки готовы")

    def frame(self, want):
        if want < 0 or want >= self.n:
            raise AnalyzeError("кадр %d вне диапазона 0..%d" % (want, self.n - 1))

        if want < self.at:
            base = -1
            for k in self.snaps:
                if k <= want and k > base:
                    base = k
            if base >= 0:
                self.buf = bytearray(self.snaps[base])
                self.at = base
            else:
                self.buf = bytearray(FRAME_SIZE_BYTES)
                self.at = -1

        tiles = 0
        for i in range(self.at + 1, want + 1):
            tiles = self._apply(i, self.buf)
        self.at = want
        self.last_tiles = tiles
        return self.buf


def to_png(bitmap, scale=1):
    """bitmap: bytearray of FRAME_SIZE_BYTES. Returns PNG bytes."""
    import numpy as np
    import cv2

    a = np.frombuffer(bytes(bitmap), dtype=np.uint8).reshape(HEIGHT, ROW_SIZE)
    bits = np.unpackbits(a, axis=1)[:, :WIDTH] * 255
    if scale > 1:
        bits = np.repeat(np.repeat(bits, scale, axis=0), scale, axis=1)
    ok, buf = cv2.imencode(".png", bits)
    if not ok:
        raise AnalyzeError("не удалось закодировать PNG")
    return buf.tobytes()


def _cli():
    import argparse
    import sys

    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("--frame", type=int, default=-1)
    ap.add_argument("--png")
    ap.add_argument("--scale", type=int, default=2)
    ap.add_argument("--quick", action="store_true")
    a = ap.parse_args()

    def prog(p, l):
        sys.stdout.write("\r%-40s %5.1f%%" % (l, p))
        sys.stdout.flush()

    r = analyze(a.file, deep=not a.quick, progress=prog)
    print()
    h = r["header"]
    print("magic      %08X  %s" % (h["magic"], h["profile"]))
    print("title      %s" % h["title"])
    print("frames     %d" % h["frames"])
    print("index[0]   %d" % r["index"][0])
    print("audio_start %d" % h["audio_start"])
    print("samples    %d" % h["samples"])
    print("q_flags    %d  wash %d  stats %d" % (h["q_flags"], h["wash"], h["stats"]))
    s = r["stats"]
    print("frame bytes min %d  max %d  avg %.1f  empty %d"
          % (s["min_frame"], s["max_frame"], s["avg_frame"], s["empty_frames"]))
    print("video %.2f MB  audio %.2f MB (ожидается %.2f MB)"
          % (s["video_bytes"] / 1048576.0, s["audio_bytes"] / 1048576.0,
             s["expected_audio"] / 1048576.0))
    if s["trailing"] > 4096:
        print("за контейнером %.2f MB — вероятно дамп всего чипа"
              % (s["trailing"] / 1048576.0))
    if r["issues"]:
        print("ISSUES:")
        for x in r["issues"][:20]:
            print("  " + x)
    else:
        print("ISSUES: none")

    if a.frame >= 0:
        d = Decoder(a.file, h, r["index"])
        bm = d.frame(a.frame)
        d.close()
        out = a.png or ("frame_%d.png" % a.frame)
        with open(out, "wb") as f:
            f.write(to_png(bm, a.scale))
        print("PNG: %s" % os.path.abspath(out))


if __name__ == "__main__":
    _cli()