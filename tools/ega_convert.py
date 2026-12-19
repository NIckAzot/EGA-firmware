#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ega_convert.py - MP4 -> EGA .bin converter. No tkinter, no serial.

Two output modes, byte-compatible with the firmware and existing files:
  mode="flash"  magic 0x42415050, q_flags 0, IMA ADPCM 8 kHz
  mode="sd"     magic 0x42415051, q_flags 5, PCM16 48 kHz

File layout:
  0..3   magic
  4..15  title, 12 bytes, NUL padded
  16..19 total_frames
  20..23 audio_start
  24..27 sample_count
  28     wash    (legacy, firmware ignores)
  29     stats   (legacy, firmware ignores)
  30     q_flags (bit0 = PCM, bit2 = 16-bit)
  31     padding
  then frame index (frames * 4, absolute offsets), tile deltas, audio.

Streaming: frames are never all held in RAM, tile deltas go to a temp file.
cv2 / numpy are imported lazily so a GUI can start without them installed.
"""

import array
import os
import struct
import subprocess
import tempfile
import wave

WIDTH, HEIGHT = 320, 240
FRAME_SIZE_BYTES = WIDTH * HEIGHT // 8      # 9600
TILES_X, TILES_Y = 40, 30
TOTAL_TILES = TILES_X * TILES_Y
ROW_SIZE = 40
HEADER_SIZE = 32

FORMAT_MAGIC = 0x42415050
FORMAT_MAGIC_HQ = 0x42415051
SD_SAMPLE_RATE = 48000
FLASH_SAMPLE_RATE = 8000

STEP = [
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,
    34,37,41,45,50,55,60,66,73,80,88,97,107,118,
    130,143,157,173,190,209,230,253,279,307,
    337,371,408,449,494,544,598,658,724,796,
    876,963,1060,1166,1282,1411,1552,1707,1878,2066,
    2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,
    5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,
    15289,16818,18500,20350,22385,24623,27086,29794,32767
]
IDX = [-1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8]


class Cancelled(Exception):
    pass


class ConvertError(Exception):
    pass


def _bayer(np):
    return np.array([[0, 8, 2, 10],
                     [12, 4, 14, 6],
                     [3, 11, 1, 9],
                     [15, 7, 13, 5]], dtype=np.int16)


def _dither(np, gray, threshold, strength=32):
    h, w = gray.shape
    tile = np.tile(_bayer(np), ((h + 3) // 4, (w + 3) // 4))[:h, :w]
    offset = (tile * strength) // 15 - (strength // 2)
    return ((gray.astype(np.int16) + offset) >= threshold).astype(np.uint8)


def convert(mp4, out_path, mode="flash", *,
            ffmpeg="ffmpeg", title="VIDEO",
            threshold=128, invert=False, denoise=False,
            scale="nearest", dither=False, max_frames=0,
            wash=0, stats=0, progress=None, log=None, cancel=None):

    import cv2
    import numpy as np

    def say(m):
        if log:
            log(m)

    def tick(pct, label):
        if cancel and cancel():
            raise Cancelled()
        if progress:
            progress(pct, label)

    if not os.path.isfile(mp4):
        raise ConvertError("MP4 не найден: %s" % mp4)
    if mode not in ("flash", "sd"):
        raise ConvertError("неизвестный режим: %s" % mode)

    out_dir = os.path.dirname(os.path.abspath(out_path))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)

    tmpdir = tempfile.mkdtemp(prefix="ega_conv_")
    dat_path = os.path.join(tmpdir, "video.dat")
    tiles_path = os.path.join(tmpdir, "tiles.bin")
    wav_path = os.path.join(tmpdir, "audio.wav")
    err_path = os.path.join(tmpdir, "ffmpeg_err.txt")

    try:
        # ---------------- 1. metadata from the container ----------------
        # OpenCV reads only FPS and frame count. Pixels come from ffmpeg as
        # raw gray, so there is no lossy intermediate: the threshold now sees
        # the original image, not x264 artifacts. This also drops libx264,
        # the only GPL component in the pipeline.
        meta = cv2.VideoCapture(mp4)
        if not meta.isOpened():
            raise ConvertError("OpenCV не открыл %s (не-ASCII путь? кодек?)" % mp4)
        fps = meta.get(cv2.CAP_PROP_FPS)
        if fps <= 0:
            fps = 30.0
        total_hint = int(meta.get(cv2.CAP_PROP_FRAME_COUNT)) or 0
        meta.release()
        limit = max_frames if max_frames > 0 else (total_hint or 10 ** 9)
        say("FPS источника %.3f, кадров в источнике %d, лимит %d"
            % (fps, total_hint, limit))

        # ---------------- 2. ffmpeg raw gray -> 1bpp ----------------
        filters = []
        if denoise:
            filters.append("hqdn3d=4:3:6:4.5")
        flag = "neighbor" if scale == "nearest" else "bilinear"
        filters.append("scale=%d:%d:flags=%s" % (WIDTH, HEIGHT, flag))

        tick(1, "поток ffmpeg")
        say("ffmpeg: %s -> rawvideo gray %dx%d" % (",".join(filters), WIDTH, HEIGHT))

        frame_bytes = WIDTH * HEIGHT
        stopped_early = False
        processed = 0

        # stderr goes to a file, not a pipe: a full stderr pipe would deadlock
        # while we are busy draining stdout.
        with open(err_path, "wb") as errf:
            proc = subprocess.Popen(
                [ffmpeg, "-loglevel", "error", "-hide_banner", "-i", mp4,
                 "-vf", ",".join(filters),
                 "-vsync", "0", "-an",
                 "-f", "rawvideo", "-pix_fmt", "gray", "-"],
                stdout=subprocess.PIPE, stderr=errf,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))

            def read_exact(n):
                buf = bytearray()
                while len(buf) < n:
                    chunk = proc.stdout.read(n - len(buf))
                    if not chunk:
                        break
                    buf += chunk
                return buf

            with open(dat_path, "wb") as out:
                while processed < limit:
                    raw = read_exact(frame_bytes)
                    if len(raw) != frame_bytes:
                        break
                    # bytearray keeps the array writable for _dither
                    gray = np.frombuffer(raw, dtype=np.uint8).reshape(HEIGHT, WIDTH)
                    if dither:
                        binary = _dither(np, gray, threshold)
                    else:
                        _, binary = cv2.threshold(gray, threshold, 1, cv2.THRESH_BINARY)
                    if invert:
                        binary = 1 - binary
                    np.packbits(binary.astype(np.uint8), axis=1).tofile(out)
                    processed += 1
                    if processed % 50 == 0:
                        frac = processed / limit if limit else 0
                        tick(1 + 39 * min(frac, 1.0), "кадры %d" % processed)
                stopped_early = processed >= limit

            proc.stdout.close()
            if stopped_early:
                # max_frames reached: ffmpeg would hit EPIPE, that is not a fault
                proc.terminate()
            rc = proc.wait()

        if rc != 0 and not stopped_early:
            msg = ""
            try:
                with open(err_path, "r", encoding="utf-8", errors="replace") as f:
                    msg = f.read().strip()[-500:]
            except Exception:
                pass
            raise ConvertError("ffmpeg вернул %d: %s" % (rc, msg))

        if processed == 0:
            raise ConvertError("не извлечено ни одного кадра")
        say("бинаризовано %d кадров" % processed)
        tick(40, "кадры готовы")

        # ---------------- 3. delta tiles ----------------
        prev = [bytearray(8) for _ in range(TOTAL_TILES)]
        offsets = []
        with open(dat_path, "rb") as src, open(tiles_path, "wb") as dst:
            for idx in range(processed):
                cur = src.read(FRAME_SIZE_BYTES)
                if len(cur) != FRAME_SIZE_BYTES:
                    raise ConvertError("обрезанный кадр %d" % idx)
                offsets.append(dst.tell())
                block = bytearray()
                for ty in range(TILES_Y):
                    base = ty * 8 * ROW_SIZE
                    for tx in range(TILES_X):
                        ti = ty * TILES_X + tx
                        p = prev[ti]
                        mask = 0
                        changed = bytearray()
                        for r in range(8):
                            v = cur[base + r * ROW_SIZE + tx]
                            if v != p[r]:
                                mask |= 1 << r
                                changed.append(v)
                                p[r] = v
                        if mask:
                            block += struct.pack("<HB", ti, mask)
                            block += changed
                block += struct.pack("<H", 0xFFFF)
                dst.write(block)
                if idx % 100 == 0:
                    tick(40 + 30 * idx / processed, "тайлы %d / %d" % (idx, processed))
        tick(70, "тайлы готовы")

        # ---------------- 4. audio ----------------
        duration = processed / fps
        rate = SD_SAMPLE_RATE if mode == "sd" else FLASH_SAMPLE_RATE
        say("аудио: %s, %d Гц, длительность %.2f с"
            % ("PCM16" if mode == "sd" else "IMA ADPCM", rate, duration))
        tick(72, "извлечение аудио")

        subprocess.run([ffmpeg, "-loglevel", "error", "-hide_banner", "-i", mp4,
                        "-vn", "-acodec", "pcm_s16le", "-ar", str(rate), "-ac", "1",
                        "-y", wav_path], check=True,
                       creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))

        with wave.open(wav_path, "rb") as w:
            n = w.getnframes()
            raw = w.readframes(n)

        target_samples = int(duration * rate)
        if target_samples <= 0:
            target_samples = n

        if mode == "sd":
            need = target_samples * 2
            if len(raw) >= need:
                audio = raw[:need]
            else:
                audio = raw + b"\x00" * (need - len(raw))
            sample_count = target_samples
            q_flags = 5           # PCM + 16-bit
            magic = FORMAT_MAGIC_HQ
        else:
            samples = array.array("h")
            samples.frombytes(raw[:len(raw) - (len(raw) % 2)])
            out_ad = bytearray()
            pred = samples[0] if samples else 0
            si = 0
            out_ad += struct.pack("<h", pred)
            cnt, cb = 0, 0
            for i in range(1, len(samples)):
                d = samples[i] - pred
                step = STEP[si]
                dl = 0
                if d < 0:
                    dl, d = 8, -d
                if d >= step:
                    dl |= 4
                    d -= step
                if d >= step >> 1:
                    dl |= 2
                    d -= step >> 1
                if d >= step >> 2:
                    dl |= 1
                dd = step >> 3
                if dl & 4:
                    dd += step
                if dl & 2:
                    dd += step >> 1
                if dl & 1:
                    dd += step >> 2
                if dl & 8:
                    dd = -dd
                pred = max(-32768, min(32767, pred + dd))
                si = max(0, min(88, si + IDX[dl]))
                if cnt == 0:
                    cb = dl & 0xF
                    cnt = 1
                else:
                    cb |= (dl & 0xF) << 4
                    out_ad.append(cb)
                    cb, cnt = 0, 0
                if i % 200000 == 0:
                    tick(74 + 14 * i / max(1, len(samples)), "ADPCM %d" % i)
            if cnt == 1:
                out_ad.append(cb)

            sample_count = target_samples
            need = sample_count // 2
            if len(out_ad) > need:
                out_ad = out_ad[:need]
            else:
                out_ad += b"\x00" * (need - len(out_ad))
            audio = bytes(out_ad)
            q_flags = 0
            magic = FORMAT_MAGIC

        tick(90, "аудио готово")

        # ---------------- 5. assemble ----------------
        index_size = processed * 4
        video_size = os.path.getsize(tiles_path)
        audio_start = HEADER_SIZE + index_size + video_size

        tb = title[:12].upper().encode("ascii", errors="replace")[:12].ljust(12, b"\0")

        with open(out_path, "wb") as out:
            out.write(struct.pack("<I", magic))
            out.write(tb)
            out.write(struct.pack("<I", processed))
            out.write(struct.pack("<I", audio_start))
            out.write(struct.pack("<I", sample_count))
            out.write(struct.pack("<BBBB", wash & 1, stats & 1, q_flags, 0))
            # Tile data follows the header AND the frame index.
            # Offsets were measured in a stand-alone tiles file starting at 0,
            # so both regions must be added. Adding only HEADER_SIZE pointed
            # every frame into the index itself and produced garbage video.
            for off in offsets:
                out.write(struct.pack("<I", off + HEADER_SIZE + index_size))
            with open(tiles_path, "rb") as t:
                while True:
                    chunk = t.read(1 << 20)
                    if not chunk:
                        break
                    out.write(chunk)
            out.write(audio)

        # Self-check: the first frame must start right after header + index.
        expect_first = HEADER_SIZE + index_size
        with open(out_path, "rb") as chk:
            chk.seek(HEADER_SIZE)
            got_first = struct.unpack("<I", chk.read(4))[0]
        if got_first != expect_first:
            raise ConvertError("index[0] = %d, expected %d" % (got_first, expect_first))
        say("index[0] = %d (ожидалось %d) — OK" % (got_first, expect_first))

        tick(100, "готово")
        size = os.path.getsize(out_path)
        say("%s: %d кадров, %.2f МБ, audio_start %d, samples %d"
            % (os.path.basename(out_path), processed, size / 1048576.0,
               audio_start, sample_count))

        return {"frames": processed, "size": size, "fps": fps,
                "duration": duration, "audio_start": audio_start,
                "sample_count": sample_count, "magic": magic,
                "q_flags": q_flags, "path": out_path}

    finally:
        for p in (dat_path, tiles_path, wav_path, err_path):
            try:
                os.remove(p)
            except Exception:
                pass
        try:
            os.rmdir(tmpdir)
        except Exception:
            pass