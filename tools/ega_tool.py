#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ega_tool.py - EGA device tool.

Blocks follow the real workflow:
  1 Устройство        port, chip identification
  2 Прошивка платы    SWD, once per board
  3 Проверка памяти   erase self-test, last-write trace
  4 Конвертация       MP4 -> .bin
  5 Анализ и превью   structure check, frame viewer
  6 Обмен с платой    write / verify / read back / copy to SD
  7 Журнал

Vocabulary: ".bin" is the file on the PC, "память платы" is the SPI NOR chip.

Threading: workers never touch tkinter. They post to a queue; the main thread
drains it. Exactly one worker at a time, guarded by a synchronous interlock.
"""

import base64
import datetime
import glob
import json
import os
import queue
import shutil
import subprocess
import sys
import threading
import time
import traceback

import tkinter as tk
from tkinter import ttk, filedialog, messagebox

from ega_flash import (EgaFlash, EgaFlashError, MAGIC_BAUD,
                       list_ports, find_port)
import ega_convert
import ega_analyze

TOOL_VERSION = "4.0.1"

KIB = 1024
MIB = 1024 * 1024

MONO_DEFAULT = 11
MONO_MIN = 8
MONO_MAX = 22

PAL = {
    "bg":      "#1a1a1a",
    "panel":   "#242424",
    "fg":      "#ffb000",
    "title":   "#ffcc55",
    "hint":    "#c8c8c8",
    "entry":   "#2d2d2d",
    "trough":  "#0d0d0d",
    "btn":     "#333333",
    "btn_hi":  "#444444",
    "btn_dis": "#2a2a2a",
    "fg_dis":  "#7a7a7a",
    "border":  "#3a3a3a",
    "log_bg":  "#101010",
    "idle":    "#555555",
    "run":     "#ffb000",
    "ok":      "#7fd17f",
    "err":     "#ff6b6b",
    "warn":    "#ffd166",
}


def base_path():
    if getattr(sys, "frozen", False):
        return os.path.dirname(sys.executable)
    return os.path.dirname(os.path.abspath(__file__))


def resource_path(rel):
    if getattr(sys, "frozen", False):
        return os.path.join(getattr(sys, "_MEIPASS", base_path()), rel)
    return os.path.join(base_path(), rel)


CONFIG_PATH = os.path.join(base_path(), "ega_tool.json")


def load_config():
    try:
        with open(CONFIG_PATH, "r", encoding="utf-8") as f:
            d = json.load(f)
        return d if isinstance(d, dict) else {}
    except Exception:
        return {}


def save_config(d):
    try:
        with open(CONFIG_PATH, "w", encoding="utf-8") as f:
            json.dump(d, f, ensure_ascii=False, indent=2)
    except Exception:
        pass


def candidate_roots():
    """Places worth probing both in a frozen build and when run from source."""
    out = []
    b = base_path()
    for r in (b, os.path.dirname(b), resource_path("")):
        if r and r not in out:
            out.append(r)
    for drive in ("C:", "D:", "E:", "F:"):
        for sub in ("EGA\\release_unified", "EGA\\release_package", "EGA\\release"):
            p = os.path.join(drive + os.sep, sub)
            if p not in out:
                out.append(p)
    return out


def find_bundled_firmware():
    seen = set()
    for r in candidate_roots():
        for sub in ("prebuilt_bin", os.path.join("release_unified", "prebuilt_bin")):
            d = os.path.join(r, sub)
            if d in seen or not os.path.isdir(d):
                continue
            seen.add(d)
            # The manifest names the image explicitly. Name sorting would
            # pick v4.0.9 over v4.0.10, so prefer the manifest when present.
            mf = os.path.join(d, "manifest.txt")
            if os.path.isfile(mf):
                try:
                    with open(mf, "r", encoding="utf-8-sig") as f:
                        for line in f:
                            k, _, v = line.partition(":")
                            if k.strip() == "file":
                                cand = os.path.join(d, v.strip())
                                if os.path.isfile(cand):
                                    return cand
                                break
                except OSError:
                    pass

            c = sorted(glob.glob(os.path.join(d, "unified_ega_*.bin")))
            if c:
                return c[-1]
    return None




def is_bundled_path(p):
    """True if p lives inside the PyInstaller extraction dir (ephemeral).

    Every launch unpacks into a fresh _MEIxxxxx temp folder, so persisting
    such a path guarantees a dead path on the next run. This was the root
    cause of the recurring "ffmpeg not found".
    """
    if not getattr(sys, "frozen", False):
        return False
    mp = getattr(sys, "_MEIPASS", "")
    if not mp or not p:
        return False
    try:
        a = os.path.normcase(os.path.abspath(p))
        b = os.path.normcase(os.path.abspath(mp))
        return a == b or a.startswith(b + os.sep)
    except Exception:
        return False


def find_openocd():
    """OpenOCD next to the exe, in PlatformIO packages, or in PATH."""
    exe = "openocd.exe"
    roots = [base_path(), resource_path("")]
    roots.extend(candidate_roots())
    for drive in ("C:", "D:"):
        roots.append(os.path.join(drive + os.sep, ".platformio", "packages"))
    roots.append(os.path.expandvars(r"%USERPROFILE%\.platformio\packages"))
    seen = set()
    for r in roots:
        for sub in ("openocd/bin", "openocd", "tool-openocd/bin", "bin", ""):
            d = os.path.join(r, sub)
            if d in seen or not os.path.isdir(d):
                continue
            seen.add(d)
            q = os.path.join(d, exe)
            if os.path.isfile(q):
                return q
    return shutil.which(exe) or ""


def find_openocd_scripts(oo):
    """Scripts dir must contain target/ and interface/ subdirs."""
    if not oo:
        return ""
    base = os.path.dirname(os.path.dirname(os.path.abspath(oo)))
    for sub in ("openocd/scripts", "share/openocd/scripts", "scripts"):
        q = os.path.join(base, sub)
        if os.path.isdir(os.path.join(q, "target")):
            return q
    return ""


def find_ffmpeg():
    seen = set()
    for r in candidate_roots():
        for sub in ("", "bin"):
            d = os.path.join(r, sub)
            if d in seen or not os.path.isdir(d):
                continue
            seen.add(d)
            p = os.path.join(d, "ffmpeg.exe")
            if os.path.isfile(p):
                return p
    return shutil.which("ffmpeg") or ""


def setup_error_logging():
    log = os.path.join(base_path(), "error_log.txt")

    def hook(et, ev, tb):
        if issubclass(et, KeyboardInterrupt):
            sys.__excepthook__(et, ev, tb)
            return
        with open(log, "a", encoding="utf-8") as f:
            f.write("\n[%s]\n" % datetime.datetime.now())
            traceback.print_exception(et, ev, tb, file=f)
        traceback.print_exception(et, ev, tb)

    sys.excepthook = hook


class Cancelled(Exception):
    pass


class Lamp:
    """Square state indicator plus a short verdict, readable at a glance."""

    def __init__(self, parent, title=""):
        self.f = tk.Frame(parent, bg=PAL["panel"])
        if title:
            tk.Label(self.f, text=title, bg=PAL["panel"], fg=PAL["hint"],
                     font=("Segoe UI", 10)).pack(side="left", padx=(0, 6))
        self.cv = tk.Canvas(self.f, width=18, height=18, bg=PAL["panel"],
                            highlightthickness=0)
        self.cv.pack(side="left")
        self.rect = self.cv.create_rectangle(2, 2, 16, 16, fill=PAL["idle"],
                                             outline=PAL["border"])
        self.lbl = tk.Label(self.f, text="ожидание", bg=PAL["panel"],
                            fg=PAL["hint"], font=("Consolas", 10),
                            width=46, anchor="w")
        self.lbl.pack(side="left", padx=8)

    def set(self, state, text):
        col = PAL.get(state, PAL["idle"])
        self.cv.itemconfig(self.rect, fill=col, outline=col)
        self.lbl.config(text=text, fg=col if state != "idle" else PAL["hint"])


class App:
    def __init__(self, root):
        self.root = root
        root.title("EGA Tool %s" % TOOL_VERSION)
        root.geometry("1060x920")
        root.minsize(920, 660)
        try:
            ico = os.path.join(base_path(), "ega_tool.ico")
            if os.path.isfile(ico):
                root.iconbitmap(ico)
        except Exception:
            pass

        self.cfg = load_config()
        self.mono_size = int(self.cfg.get("mono_size", MONO_DEFAULT))
        self.mono_size = max(MONO_MIN, min(MONO_MAX, self.mono_size))

        self.q = queue.Queue()
        self.worker = None
        self.cancel = threading.Event()
        self.chip = None
        self.an = None
        self.dec = None
        self._img = None
        self._t_start = None
        self._warned = False
        self._lamp_set = set()
        self._running = False
        self._fw_flashed = False
        self._fw_pulse = False
        self._fw_phase = 0
        self._last_bar = None
        self.lamps = {}
        self.buttons = []

        self._apply_theme()
        self._build_scroll()
        self._build_ui()
        self._bind_global_keys()
        self.refresh_ports()
        self._show_versions()
        self._poll()
        root.protocol("WM_DELETE_WINDOW", self._on_close)

    # ---------------- theme ----------------

    def _apply_theme(self):
        self.root.configure(bg=PAL["bg"])
        st = ttk.Style()
        st.theme_use("clam")
        st.configure(".", background=PAL["panel"], foreground=PAL["fg"],
                     font=("Segoe UI", 11))
        st.configure("TFrame", background=PAL["panel"])
        st.configure("TLabelframe", background=PAL["panel"],
                     bordercolor=PAL["border"], relief="solid", borderwidth=1)
        st.configure("TLabelframe.Label", background=PAL["panel"],
                     foreground=PAL["title"], font=("Segoe UI", 12, "bold"))
        st.configure("TLabel", background=PAL["panel"], foreground=PAL["fg"])
        st.configure("Hint.TLabel", background=PAL["panel"], foreground=PAL["hint"],
                     font=("Segoe UI", 10))
        st.configure("TButton", background=PAL["btn"], foreground=PAL["fg"],
                     borderwidth=1, bordercolor=PAL["border"],
                     focusthickness=0, padding=6)
        st.map("TButton",
               background=[("active", PAL["btn_hi"]), ("disabled", PAL["btn_dis"])],
               foreground=[("disabled", PAL["fg_dis"])])
        st.configure("TEntry", fieldbackground=PAL["entry"], foreground=PAL["fg"],
                     insertcolor=PAL["fg"], bordercolor=PAL["border"])
        st.map("TEntry", fieldbackground=[("disabled", PAL["btn_dis"])],
               foreground=[("disabled", PAL["fg_dis"])])
        st.configure("TCombobox", fieldbackground=PAL["entry"], background=PAL["btn"],
                     foreground=PAL["fg"], arrowcolor=PAL["fg"],
                     bordercolor=PAL["border"])
        st.map("TCombobox", fieldbackground=[("readonly", PAL["entry"])],
               foreground=[("readonly", PAL["fg"])],
               background=[("readonly", PAL["btn"])])
        # clam draws a bevel and a trough border; at value=100 the fill stops
        # short of the edges and a full bar reads as 99%. Flatten both.
        st.configure("TProgressbar", background=PAL["fg"], troughcolor=PAL["trough"],
                     bordercolor=PAL["trough"], lightcolor=PAL["fg"],
                     darkcolor=PAL["fg"], borderwidth=0, relief="flat",
                     thickness=14, padding=0)
        st.configure("Horizontal.TProgressbar", borderwidth=0, relief="flat")
        st.configure("Amber.Horizontal.TScale", background=PAL["fg"],
                     troughcolor=PAL["trough"], bordercolor=PAL["border"],
                     lightcolor=PAL["fg"], darkcolor=PAL["fg"], gripcount=0)
        st.map("Amber.Horizontal.TScale", background=[("active", "#ffc94d")])
        st.configure("Vertical.TScrollbar", background=PAL["btn"],
                     troughcolor=PAL["bg"], bordercolor=PAL["border"],
                     arrowcolor=PAL["fg"])
        st.map("Vertical.TScrollbar", background=[("active", PAL["btn_hi"])])
        for opt, val in (("background", PAL["entry"]), ("foreground", PAL["fg"]),
                         ("selectBackground", PAL["btn_hi"]),
                         ("selectForeground", PAL["fg"])):
            self.root.option_add("*TCombobox*Listbox." + opt, val)

    def _build_scroll(self):
        outer = tk.Frame(self.root, bg=PAL["bg"])
        outer.pack(fill="both", expand=True)
        self.canvas = tk.Canvas(outer, highlightthickness=0, bg=PAL["bg"])
        self.canvas.pack(side="left", fill="both", expand=True)
        sb = ttk.Scrollbar(outer, orient="vertical", command=self.canvas.yview)
        sb.pack(side="right", fill="y")
        self.canvas.configure(yscrollcommand=sb.set)
        self.body = tk.Frame(self.canvas, bg=PAL["bg"])
        self.win = self.canvas.create_window((0, 0), window=self.body, anchor="nw")
        self.body.bind("<Configure>",
                       lambda e: self.canvas.configure(scrollregion=self.canvas.bbox("all")))
        self.canvas.bind("<Configure>",
                         lambda e: self.canvas.itemconfig(self.win, width=e.width))

    def _bind_global_keys(self):
        self.root.bind_all("<MouseWheel>", self._on_wheel)
        self.root.bind_all("<Button-4>", lambda e: self._on_wheel(e, -1))
        self.root.bind_all("<Button-5>", lambda e: self._on_wheel(e, 1))
        self.root.bind_all("<Control-KeyPress>", self._global_ctrl)

    def _on_wheel(self, e, direction=None):
        """Scroll the text widget under the pointer, otherwise the page."""
        if direction is None:
            # Windows: delta +120 (wheel away) must scroll up, i.e. -1 unit.
            step = -int(e.delta / 120) if getattr(e, "delta", 0) else 0
        else:
            step = direction
        if step == 0:
            return "break"

        try:
            w = self.root.winfo_containing(e.x_root, e.y_root)
        except Exception:
            w = None

        targets = {self.log_text: self.log_text, self.an_text: self.an_text,
                   self.log_sb: self.log_text}
        t = w
        while t is not None:
            if t in targets:
                tgt = targets[t]
                first, last = tgt.yview()
                if not (first <= 0.0 and last >= 1.0):
                    tgt.yview_scroll(step, "units")
                    return "break"
                break
            t = getattr(t, "master", None)

        self.canvas.yview_scroll(step, "units")
        return "break"

    def _global_ctrl(self, e):
        # Keycode keeps zoom working regardless of the active keyboard layout.
        kc = getattr(e, "keycode", 0)
        ks = (e.keysym or "").lower()
        if kc in (187, 107) or ks in ("plus", "equal", "kp_add"):
            return self._zoom(1)
        if kc in (189, 109) or ks in ("minus", "kp_subtract"):
            return self._zoom(-1)
        if kc == 48 or ks == "0":
            return self._zoom(0)
        return None

    def _zoom(self, delta):
        self.mono_size = MONO_DEFAULT if delta == 0 else \
            max(MONO_MIN, min(MONO_MAX, self.mono_size + delta))
        f = ("Consolas", self.mono_size)
        self.log_text.config(font=f)
        self.an_text.config(font=f)
        self.font_var.set("шрифт %d" % self.mono_size)
        self._persist()
        return "break"

    @staticmethod
    def _clean_path(s):
        # Explorer "Copy as path" wraps the path in quotes; strip them.
        return (s or "").strip().strip('"').strip()

    def _saved_or_find(self, key, finder):
        """Trust a saved path only if it exists and is not ephemeral."""
        p = self._clean_path(self.cfg.get(key, ""))
        if p and os.path.isfile(p) and not is_bundled_path(p):
            return p
        return finder() or ""

    def _persist(self):
        self.cfg["mono_size"] = self.mono_size
        for key, var in (("firmware", self.fw_var), ("openocd", self.cp_var),
                         ("ffmpeg", self.ffmpeg_var)):
            v = self._clean_path(var.get())
            # Bundled resources live in a fresh _MEIxxxxx dir on every launch.
            # Saving such a path guarantees a dead path next run.
            if v and not is_bundled_path(v):
                self.cfg[key] = v
            else:
                self.cfg.pop(key, None)
        save_config(self.cfg)

    def _btn(self, parent, text, cmd):
        b = ttk.Button(parent, text=text, command=cmd)
        self.buttons.append(b)
        return b

    def _hint(self, parent, text, row, span=3):
        ttk.Label(parent, text=text, style="Hint.TLabel", justify="left").grid(
            row=row, column=0, columnspan=span, sticky="w", pady=(6, 0))

    def _add_lamp(self, parent, name, row, title="", span=4):
        lm = Lamp(parent, title)
        lm.f.grid(row=row, column=0, columnspan=span, sticky="w", pady=(0, 6))
        self.lamps[name] = lm
        return lm

    def _check(self, parent, text, var):
        return tk.Checkbutton(parent, text=text, variable=var,
                              bg=PAL["panel"], fg=PAL["fg"],
                              selectcolor=PAL["entry"],
                              activebackground=PAL["panel"],
                              activeforeground=PAL["fg"],
                              highlightthickness=0, bd=0,
                              font=("Segoe UI", 11))

    def _radio(self, parent, text, var, val):
        return tk.Radiobutton(parent, text=text, variable=var, value=val,
                              bg=PAL["panel"], fg=PAL["fg"],
                              selectcolor=PAL["entry"],
                              activebackground=PAL["panel"],
                              activeforeground=PAL["fg"],
                              highlightthickness=0, bd=0,
                              font=("Segoe UI", 11))

    # ---------------- UI ----------------

    def _build_ui(self):
        b = self.body

        # ---- 1 device ----
        f = ttk.LabelFrame(b, text="1. Устройство", padding=10)
        f.pack(fill="x", padx=10, pady=6)
        self._add_lamp(f, "dev", 0)
        ttk.Label(f, text="COM порт:").grid(row=1, column=0, sticky="w")
        self.port_var = tk.StringVar()
        self.port_cb = ttk.Combobox(f, textvariable=self.port_var, width=48,
                                    state="readonly")
        self.port_cb.grid(row=1, column=1, padx=6, sticky="w")
        ttk.Button(f, text="Обновить", command=self.refresh_ports).grid(row=1, column=2)
        self._btn(f, "Подключиться", self.op_id).grid(row=1, column=3, padx=6)
        self.chip_var = tk.StringVar(value="чип не определён")
        tk.Label(f, textvariable=self.chip_var, bg=PAL["panel"], fg=PAL["fg"],
                 font=("Consolas", 11, "bold")).grid(row=2, column=0, columnspan=4,
                                                     sticky="w", pady=(8, 0))
        self._hint(f, "Порт открывается на 31337 бод — плата сама входит в режим "
                      "обмена из корневого меню (PA1 = LOW).", 3)

        # ---- 2 firmware ----
        f = ttk.LabelFrame(b, text="2. Прошивка платы через ST-Link (один раз)", padding=10)
        f.pack(fill="x", padx=10, pady=6)
        self._add_lamp(f, "fw", 0)
        fw = self._saved_or_find("firmware", find_bundled_firmware)
        self.fw_var = tk.StringVar(value=fw)
        ttk.Label(f, text="Прошивка:").grid(row=1, column=0, sticky="w")
        ttk.Entry(f, textvariable=self.fw_var, width=64).grid(row=1, column=1, padx=6)
        ttk.Button(f, text="Обзор", command=self.pick_fw).grid(row=1, column=2)
        cp = self._saved_or_find("openocd", find_openocd)
        self.cp_var = tk.StringVar(value=cp)
        ttk.Label(f, text="OpenOCD:").grid(row=2, column=0, sticky="w", pady=4)
        ttk.Entry(f, textvariable=self.cp_var, width=64).grid(row=2, column=1, padx=6)
        ttk.Button(f, text="Обзор", command=self.pick_cp).grid(row=2, column=2)

        self.fw_hint = tk.StringVar()
        tk.Label(f, textvariable=self.fw_hint, bg=PAL["panel"], fg=PAL["hint"],
                 font=("Consolas", 9), justify="left", anchor="w").grid(
            row=3, column=0, columnspan=3, sticky="w", pady=(6, 0))
        self._refresh_fw_hint()

        self._btn(f, "Прошить плату (SWD)", self.op_flash_mcu).grid(
            row=4, column=0, columnspan=3, sticky="ew", pady=(8, 0))
        self.pb_fw = ttk.Progressbar(f, orient="horizontal", mode="determinate")
        self.pb_fw.grid(row=5, column=0, columnspan=3, sticky="ew", pady=(8, 0))
        self.pb_fw.grid_remove()
        self._hint(f, "Делается один раз на плату. ПОСЛЕ прошивки перезагрузите плату "
                      "или переподключите USB — иначе порт может не открыться.\n"
                      "Дальше вся работа с памятью идёт по USB, без SWD.", 6)

        # ---- 3 memory checks ----
        f = ttk.LabelFrame(b, text="3. Проверка памяти платы", padding=10)
        f.pack(fill="x", padx=10, pady=6)
        lrow = ttk.Frame(f)
        lrow.grid(row=0, column=0, columnspan=3, sticky="w", pady=(0, 6))
        for name, title in (("mem_test", "Тест стирания:"),
                            ("mem_trace", "Диагностика записи:")):
            lm = Lamp(lrow, title)
            lm.f.pack(side="left", padx=(0, 24))
            self.lamps[name] = lm
        r = ttk.Frame(f)
        r.grid(row=1, column=0, columnspan=3, sticky="ew")
        self._btn(r, "Тест стирания", self.op_selftest).pack(
            side="left", expand=True, fill="x", padx=3)
        self._btn(r, "Диагностика последней записи", self.op_erasedbg).pack(
            side="left", expand=True, fill="x", padx=3)
        self._hint(f, "Тест стирания: проверяет цепочку записи на свободном секторе "
                      "15 МБ, видео не трогает. Можно делать в любой момент.\n"
                      "Диагностика последней записи: статусы стирания во время "
                      "записи. До первой записи данных нет — это нормально, не ошибка.", 2)

        # ---- 4 conversion ----
        fc = ttk.LabelFrame(b, text="4. Конвертация видео", padding=10)
        fc.pack(fill="x", padx=10, pady=6)
        self._add_lamp(fc, "conv", 0)
        self.ffmpeg_var = tk.StringVar(value=self._saved_or_find("ffmpeg", find_ffmpeg))
        self.mp4_var = tk.StringVar(value=self.cfg.get("mp4", ""))
        self.title_var = tk.StringVar(value="BAD_APPLE")
        self.mode_var = tk.StringVar(value="flash")
        self.thr_var = tk.IntVar(value=128)
        self.denoise_var = tk.BooleanVar(value=False)
        self.invert_var = tk.BooleanVar(value=False)
        self.dither_var = tk.BooleanVar(value=False)
        self.scale_var = tk.StringVar(value="nearest")
        self.maxf_var = tk.StringVar(value="0")

        ttk.Label(fc, text="MP4:").grid(row=1, column=0, sticky="w")
        ttk.Entry(fc, textvariable=self.mp4_var, width=64).grid(row=1, column=1, padx=6)
        ttk.Button(fc, text="Обзор", command=self.pick_mp4).grid(row=1, column=2)
        ttk.Label(fc, text="ffmpeg:").grid(row=2, column=0, sticky="w", pady=3)
        ttk.Entry(fc, textvariable=self.ffmpeg_var, width=64).grid(row=2, column=1, padx=6)
        ttk.Button(fc, text="Обзор", command=self.pick_ffmpeg).grid(row=2, column=2)
        ttk.Label(fc, text="Название (12):").grid(row=3, column=0, sticky="w", pady=3)
        ttk.Entry(fc, textvariable=self.title_var, width=16).grid(row=3, column=1,
                                                                  sticky="w", padx=6)
        mr = ttk.Frame(fc)
        mr.grid(row=4, column=0, columnspan=3, sticky="w", pady=4)
        self._radio(mr, "FLASH (ADPCM 8 кГц)", self.mode_var, "flash").pack(side="left", padx=6)
        self._radio(mr, "SD HQ (PCM16 48 кГц)", self.mode_var, "sd").pack(side="left", padx=6)

        tr = ttk.Frame(fc)
        tr.grid(row=5, column=0, columnspan=3, sticky="w", pady=4)
        ttk.Label(tr, text="Порог:").pack(side="left")
        self.thr_scale = tk.DoubleVar(value=128)
        ttk.Scale(tr, from_=0, to=255, variable=self.thr_scale, orient="horizontal",
                  length=240, style="Amber.Horizontal.TScale",
                  command=lambda v: self.thr_var.set(int(float(v)))).pack(side="left", padx=6)
        thr_e = ttk.Entry(tr, textvariable=self.thr_var, width=5)
        thr_e.pack(side="left", padx=2)
        thr_e.bind("<Return>", lambda e: self.thr_scale.set(self.thr_var.get()))
        thr_e.bind("<FocusOut>", lambda e: self.thr_scale.set(self.thr_var.get()))
        ttk.Label(tr, text="  макс. кадров (0 = все):").pack(side="left")
        ttk.Entry(tr, textvariable=self.maxf_var, width=8).pack(side="left", padx=4)

        cr = ttk.Frame(fc)
        cr.grid(row=6, column=0, columnspan=3, sticky="w", pady=4)
        self._check(cr, "Denoise", self.denoise_var).pack(side="left", padx=6)
        self._check(cr, "Инверсия", self.invert_var).pack(side="left", padx=6)
        self._check(cr, "Bayer 4x4", self.dither_var).pack(side="left", padx=6)
        self._radio(cr, "nearest", self.scale_var, "nearest").pack(side="left", padx=6)
        self._radio(cr, "bilinear", self.scale_var, "bilinear").pack(side="left", padx=6)

        self._btn(fc, "Конвертировать", self.op_convert).grid(
            row=7, column=0, columnspan=3, sticky="ew", pady=(8, 0))
        self._btn(fc, "Открыть папку результатов", self.op_open_folder).grid(
            row=8, column=0, columnspan=3, sticky="ew", pady=4)
        self.conv_var = tk.StringVar(value="файл не создан")
        tk.Label(fc, textvariable=self.conv_var, bg=PAL["panel"], fg=PAL["hint"],
                 font=("Consolas", 10)).grid(row=9, column=0, columnspan=3,
                                             sticky="w", pady=(6, 0))
        self.pb_conv = ttk.Progressbar(fc, orient="horizontal", mode="determinate")
        self.pb_conv.grid(row=10, column=0, columnspan=3, sticky="ew", pady=(8, 0))
        self._hint(fc,
                   "FLASH — для записи в память платы: ADPCM 8 кГц, ~8 МБ на 3.5 мин.\n"
                   "SD HQ — для копирования на карту: PCM16 48 кГц, ~27 МБ, звук чище.\n"
                   "Порог — граница чёрное/белое: выше = больше чёрного. "
                   "Инверсия — белое на чёрном, бережёт люминофор MDA.\n"
                   "Denoise — меньше шума и изменённых тайлов, файл меньше. "
                   "Bayer 4x4 — полутона, но резко больше данных.\n"
                   "nearest — резкие пиксели (для 1 bpp лучше), bilinear — мягче, мылит края.", 11)

        # ---- 5 analysis ----
        fa = ttk.LabelFrame(b, text="5. Анализ и превью", padding=10)
        fa.pack(fill="x", padx=10, pady=6)
        self._add_lamp(fa, "an", 0)
        self._btn(fa, "Проверить структуру и подготовить просмотр", self.op_analyze).grid(
            row=1, column=0, columnspan=3, sticky="ew")
        self.an_text = tk.Text(fa, height=6, width=1, bg=PAL["log_bg"], fg=PAL["fg"],
                               insertbackground=PAL["fg"],
                               selectbackground=PAL["btn_hi"],
                               font=("Consolas", self.mono_size), wrap="word", bd=0,
                               highlightthickness=0)
        self.an_text.grid(row=2, column=0, columnspan=3, sticky="ew", pady=6)
        self.an_text.bind("<Key>", self._log_key)
        self._bind_copy(self.an_text)
        for tag, col in (("ok", PAL["ok"]), ("err", PAL["err"]), ("warn", PAL["warn"])):
            self.an_text.tag_config(tag, foreground=col)

        nav = ttk.Frame(fa)
        nav.grid(row=3, column=0, columnspan=3, sticky="ew")
        self.frame_var = tk.IntVar(value=0)
        self._btn(nav, "◀◀ -30", lambda: self.op_step(-30)).pack(side="left", padx=2)
        self._btn(nav, "◀ -1", lambda: self.op_step(-1)).pack(side="left", padx=2)
        fe = ttk.Entry(nav, textvariable=self.frame_var, width=8)
        fe.pack(side="left", padx=4)
        fe.bind("<Return>", lambda e: self.op_goto())
        self._btn(nav, "Перейти", self.op_goto).pack(side="left", padx=2)
        self._btn(nav, "+1 ▶", lambda: self.op_step(1)).pack(side="left", padx=2)
        self._btn(nav, "+30 ▶▶", lambda: self.op_step(30)).pack(side="left", padx=2)
        self._btn(nav, "Сохранить PNG", self.op_save_png).pack(side="left", padx=10)

        self.frame_scale = tk.DoubleVar(value=0)
        self.slider = ttk.Scale(fa, from_=0, to=0, variable=self.frame_scale,
                                orient="horizontal", style="Amber.Horizontal.TScale",
                                command=lambda v: self.frame_var.set(int(float(v))))
        self.slider.grid(row=4, column=0, columnspan=3, sticky="ew", pady=4)
        self.slider.bind("<ButtonRelease-1>", lambda e: self.op_goto())

        pre = ttk.Frame(fa)
        pre.grid(row=5, column=0, columnspan=3, sticky="w")
        for txt, frac in (("0", 0.0), ("25%", 0.25), ("50%", 0.5),
                          ("75%", 0.75), ("последний", 1.0)):
            self._btn(pre, txt, lambda f=frac: self.op_frac(f)).pack(side="left", padx=2)

        self.pv_info = tk.StringVar(value="кадр не выбран")
        tk.Label(fa, textvariable=self.pv_info, bg=PAL["panel"], fg=PAL["hint"],
                 font=("Consolas", 10)).grid(row=6, column=0, columnspan=3,
                                             sticky="w", pady=(6, 2))
        self.pv = tk.Canvas(fa, width=640, height=480, bg="#000000",
                            highlightthickness=1, highlightbackground=PAL["border"])
        self.pv.grid(row=7, column=0, columnspan=3, sticky="w", pady=4)
        self.pb_an = ttk.Progressbar(fa, orient="horizontal", mode="determinate")
        self.pb_an.grid(row=8, column=0, columnspan=3, sticky="ew", pady=(8, 0))
        self._hint(fa, "Анализ проверяет заголовок, монотонность адресов, структуру "
                       "каждого кадра и размер аудио.\n"
                       "Превью декодирует видео с накоплением дельт; снимки каждые "
                       "256 кадров делают листание быстрым в обе стороны.\n"
                       "Видеоформат одинаков для FLASH и SD HQ — анализ не зависит "
                       "от выбранного режима.", 9)

        # ---- 6 exchange ----
        fx = ttk.LabelFrame(b, text="6. Обмен с платой", padding=10)
        fx.pack(fill="x", padx=10, pady=6)
        self._add_lamp(fx, "io", 0)
        self.file_var = tk.StringVar(value=self.cfg.get("bin", ""))
        ttk.Label(fx, text=".bin:").grid(row=1, column=0, sticky="w")
        ttk.Entry(fx, textvariable=self.file_var, width=64).grid(row=1, column=1, padx=6)
        ttk.Button(fx, text="Обзор", command=self.pick_bin).grid(row=1, column=2)

        r1 = ttk.Frame(fx)
        r1.grid(row=2, column=0, columnspan=3, sticky="ew", pady=8)
        self._btn(r1, "Записать .bin в память платы", self.op_write).pack(
            side="left", expand=True, fill="x", padx=3)
        self._btn(r1, "Сверить .bin с памятью платы", self.op_verify).pack(
            side="left", expand=True, fill="x", padx=3)
        r2 = ttk.Frame(fx)
        r2.grid(row=3, column=0, columnspan=3, sticky="ew")
        self._btn(r2, "Считать память платы в .bin", self.op_dump).pack(
            side="left", expand=True, fill="x", padx=3)
        self._btn(r2, "Скопировать .bin на SD-карту", self.op_export_sd).pack(
            side="left", expand=True, fill="x", padx=3)
        ttk.Button(r2, text="Отмена", command=self.cancel.set).pack(
            side="left", expand=True, fill="x", padx=3)

        self.pb = ttk.Progressbar(fx, orient="horizontal", mode="determinate")
        self.pb.grid(row=4, column=0, columnspan=3, sticky="ew", pady=(10, 4))
        self.status_var = tk.StringVar(value="готов")
        tk.Label(fx, textvariable=self.status_var, bg=PAL["panel"], fg=PAL["fg"],
                 font=("Consolas", 10)).grid(row=5, column=0, columnspan=3, sticky="w")
        self._hint(fx, "Записать — стирает и программирует память платы содержимым .bin, "
                       "затем автоматически сверяет.\n"
                       "Сверить — только читает и сравнивает, ничего не меняет.\n"
                       "Считать — сохраняет ВСЁ содержимое памяти платы в .bin "
                       "(бэкап перед перезаписью).\n"
                       "Копировать на SD — обычная копия файла на карту, плата не участвует.", 6)

        # ---- 7 log ----
        fl = ttk.LabelFrame(b, text="7. Журнал", padding=6)
        fl.pack(fill="both", expand=True, padx=10, pady=6)
        cont = ttk.Frame(fl)
        cont.pack(fill="both", expand=True)
        self.log_text = tk.Text(cont, height=14, width=1, bg=PAL["log_bg"], fg=PAL["fg"],
                                insertbackground=PAL["fg"], selectbackground=PAL["btn_hi"],
                                font=("Consolas", self.mono_size), wrap="word", bd=0,
                                highlightthickness=0)
        self.log_text.pack(side="left", fill="both", expand=True)
        self.log_sb = ttk.Scrollbar(cont, command=self.log_text.yview)
        self.log_sb.pack(side="right", fill="y")
        self.log_text.config(yscrollcommand=self.log_sb.set)
        self.log_text.bind("<Key>", self._log_key)
        self._bind_copy(self.log_text)
        self.log_text.bind("<<Paste>>", lambda e: "break")
        self.log_text.bind("<<Cut>>", lambda e: "break")
        for tag, col in (("info", PAL["fg"]), ("success", PAL["ok"]),
                         ("error", PAL["err"]), ("warning", PAL["warn"])):
            self.log_text.tag_config(tag, foreground=col)
        lr = ttk.Frame(fl)
        lr.pack(fill="x", pady=(6, 0))
        ttk.Button(lr, text="Копировать всё", command=self.copy_log).pack(side="left", padx=3)
        ttk.Button(lr, text="Очистить", command=self.clear_log).pack(side="left", padx=3)
        ttk.Button(lr, text="К началу", command=lambda: self.canvas.yview_moveto(0)).pack(
            side="left", padx=3)
        ttk.Button(lr, text="A−", width=4, command=lambda: self._zoom(-1)).pack(
            side="left", padx=(14, 2))
        ttk.Button(lr, text="A+", width=4, command=lambda: self._zoom(1)).pack(
            side="left", padx=2)
        self.font_var = tk.StringVar(value="шрифт %d" % self.mono_size)
        tk.Label(lr, textvariable=self.font_var, bg=PAL["panel"], fg=PAL["hint"],
                 font=("Consolas", 10)).pack(side="left", padx=8)
        ttk.Label(lr, text="Ctrl +/− масштаб, Ctrl+0 сброс, колесо — под курсором",
                  style="Hint.TLabel").pack(side="left", padx=10)

    def _refresh_fw_hint(self):
        fw, cp = self.fw_var.get().strip(), self.cp_var.get().strip()
        if fw and os.path.isfile(fw) and cp and os.path.isfile(cp):
            self.fw_hint.set("прошивка: %s\nOpenOCD: %s"
                             % (os.path.basename(fw), cp))
            return
        miss = []
        if not (fw and os.path.isfile(fw)):
            miss.append("прошивка unified_ega_*.bin (папка prebuilt_bin релиза)")
        if not (cp and os.path.isfile(cp)):
            miss.append("openocd.exe (папка openocd рядом с программой)")
        self.fw_hint.set("не найдено автоматически: %s\n"
                         "укажите кнопкой «Обзор» — выбор запомнится в ega_tool.json"
                         % "; ".join(miss))

    # ---------------- pickers ----------------

    def pick_fw(self):
        p = filedialog.askopenfilename(filetypes=[("BIN", "*.bin")])
        if p:
            self.fw_var.set(p)
            self._refresh_fw_hint()
            self._persist()

    def pick_cp(self):
        p = filedialog.askopenfilename(
            title="Выберите openocd.exe",
            filetypes=[("OpenOCD", "openocd.exe"), ("EXE", "*.exe")])
        if p:
            self.cp_var.set(p)
            self._refresh_fw_hint()
            self._persist()

    def pick_bin(self):
        p = filedialog.askopenfilename(filetypes=[("BIN", "*.bin")])
        if p:
            self.file_var.set(p)
            self.cfg["bin"] = p
            self._persist()

    def pick_ffmpeg(self):
        p = filedialog.askopenfilename(filetypes=[("EXE", "*.exe")])
        if p:
            self.ffmpeg_var.set(p)
            self._persist()

    def pick_mp4(self):
        start = resource_path("video")
        if not os.path.isdir(start):
            cur = self.mp4_var.get()
            start = os.path.dirname(cur) if cur and os.path.isdir(os.path.dirname(cur)) \
                else os.path.join(os.path.expanduser("~"), "Desktop")
        if not os.path.isdir(start):
            start = os.path.expanduser("~")
        p = filedialog.askopenfilename(initialdir=start,
                                       filetypes=[("Video", "*.mp4 *.avi *.mkv")])
        if p:
            self.mp4_var.set(p)
            name = os.path.splitext(os.path.basename(p))[0]
            self.title_var.set("".join(c if c.isascii() else "?" for c in name[:12])
                               .upper().replace(" ", "_"))
            self.cfg["mp4"] = p
            self._persist()

    def refresh_ports(self):
        ps = list_ports()
        self.port_cb["values"] = ["%s  %s" % (p["device"], p["description"]) for p in ps]
        ega = [i for i, p in enumerate(ps) if p["is_ega"]]
        if ega:
            self.port_cb.current(ega[0])
        elif ps:
            self.port_cb.current(0)
        self.log("портов найдено: %d" % len(ps), "info")

    def port(self):
        s = self.port_var.get().strip()
        if not s:
            raise EgaFlashError("порт не выбран")
        return s.split()[0]

    # ---------------- clipboard, layout independent ----------------

    def _copy_widget(self, w):
        try:
            txt = w.get("sel.first", "sel.last")
        except tk.TclError:
            return "break"
        self.root.clipboard_clear()
        self.root.clipboard_append(txt)
        return "break"

    def _select_all_widget(self, w):
        w.tag_add("sel", "1.0", "end-1c")
        w.mark_set("insert", "end-1c")
        return "break"

    def _ctrl_key(self, e, w):
        kc = getattr(e, "keycode", 0)
        ks = (e.keysym or "").lower()
        if kc == 67 or ks in ("c", "с"):
            return self._copy_widget(w)
        if kc == 65 or ks in ("a", "ф"):
            return self._select_all_widget(w)
        return None

    def _bind_copy(self, w):
        w.bind("<Control-KeyPress>", lambda e: self._ctrl_key(e, w))
        for seq in ("<Control-c>", "<Control-C>"):
            w.bind(seq, lambda e, ww=w: self._copy_widget(ww))
        for seq in ("<Control-a>", "<Control-A>"):
            w.bind(seq, lambda e, ww=w: self._select_all_widget(ww))

    # ---------------- log / queue ----------------

    def log(self, msg, tag=None):
        line = str(msg)
        print(line, flush=True)
        try:
            with open(os.path.join(base_path(), "ega_tool.log"), "a",
                      encoding="utf-8") as f:
                f.write("%s  %s\n" % (datetime.datetime.now().strftime("%H:%M:%S"), line))
        except Exception:
            pass
        self.q.put(("log", line, tag))

    def _lamp(self, name, state, text):
        self._lamp_set.add(name)
        self.q.put(("lamp", (name, state, text), None))

    def copy_log(self):
        self.root.clipboard_clear()
        self.root.clipboard_append(self.log_text.get("1.0", "end-1c"))

    def clear_log(self):
        self.log_text.delete("1.0", "end")

    def _log_key(self, e):
        if e.state & 0x4:
            return None
        if e.keysym in ("Left", "Right", "Up", "Down", "Home", "End", "Prior",
                        "Next", "Shift_L", "Shift_R", "Control_L", "Control_R"):
            return None
        return "break"

    def _poll(self):
        try:
            while True:
                kind, a, bb = self.q.get_nowait()
                try:
                    if kind == "log":
                        self.log_text.insert("end", a + "\n", bb or ())
                        self.log_text.see("end")
                    elif kind == "lamp":
                        name, state, text = a
                        if name in self.lamps:
                            self.lamps[name].set(state, text)
                    elif kind == "progress":
                        done, total, el = a
                        pct = 100.0 * done / total if total else 0.0
                        self.pb["value"] = pct
                        self._last_bar = self.pb
                        rate = done / el / KIB if el > 0 else 0.0
                        eta = (total - done) / (done / el) if el > 0 and done else 0.0
                        self.status_var.set("%.1f%%  %d / %d B  %.1f KB/s  eta %.0f s"
                                            % (pct, done, total, rate, eta))
                    elif kind == "conv":
                        pct, label = a
                        self.pb_conv["value"] = pct
                        self._last_bar = self.pb_conv
                        self.status_var.set("%.0f%%  %s" % (pct, label))
                    elif kind == "anprog":
                        pct, label = a
                        self.pb_an["value"] = pct
                        self._last_bar = self.pb_an
                        self.status_var.set("%.0f%%  %s" % (pct, label))
                    elif kind == "ioconv":
                        pct, label = a
                        self.pb["value"] = pct
                        self._last_bar = self.pb
                        self.status_var.set("%.0f%%  %s" % (pct, label))
                    elif kind == "pulse":
                        self._fw_pulse = bool(a)
                        if a:
                            self._fw_phase = 0
                            self.pb_fw.grid()
                        else:
                            self.pb_fw["value"] = 0
                            self.pb_fw.grid_remove()
                    elif kind == "convinfo":
                        self.conv_var.set(a)
                    elif kind == "chip":
                        self.chip = a
                        self.chip_var.set("%s   %d МБ   JEDEC %02X %02X %02X"
                                          % (a["name"], a["bytes"] // MIB,
                                             a["mfr"], a["type"], a["cap_id"]))
                    elif kind == "refresh":
                        self.refresh_ports()
                    elif kind == "aninfo":
                        self.an_text.delete("1.0", "end")
                        for text, tag in a:
                            self.an_text.insert("end", text + "\n", tag or ())
                    elif kind == "anready":
                        self.slider.configure(to=max(0, a - 1))
                        self.frame_scale.set(self.frame_var.get())
                    elif kind == "preview":
                        idx, png, tiles, nbytes = a
                        self._show_preview(png)
                        self.frame_var.set(idx)
                        self.frame_scale.set(idx)
                        self.pv_info.set("кадр %d из %d, %d байт, %d изменённых тайлов"
                                         % (idx, self.an["header"]["frames"] - 1,
                                            nbytes, tiles))
                    elif kind == "donequiet":
                        if a and self._last_bar is not None:
                            self._last_bar["value"] = 100
                        self.status_var.set(bb)
                        self._busy(False)
                        self._t_start = None
                    elif kind == "done":
                        if a and self._last_bar is not None:
                            self._last_bar["value"] = 100
                        self.log(bb, "success" if a else "error")
                        self.status_var.set(bb)
                        self._busy(False)
                        self._t_start = None
                except Exception:
                    print("POLL HANDLER ERROR:\n" + traceback.format_exc(), flush=True)
        except queue.Empty:
            pass
        except Exception:
            print("POLL LOOP ERROR:\n" + traceback.format_exc(), flush=True)
        if self._fw_pulse:
            self._fw_phase = (self._fw_phase + 2) % 100
            self.pb_fw["value"] = self._fw_phase

        if self.worker and self.worker.is_alive() and self._t_start:
            el = time.time() - self._t_start
            if el > 10 and not self._warned:
                self._warned = True
                self.log("операция выполняется %.0f с. Если это открытие порта — "
                         "переподключите USB или перезагрузите плату." % el, "warning")
        self.root.after(60, self._poll)

    def _show_preview(self, png):
        try:
            self._img = tk.PhotoImage(data=base64.b64encode(png))
            self.pv.delete("all")
            self.pv.create_image(320, 240, image=self._img)
        except tk.TclError as e:
            self.log("превью недоступно (Tk без PNG): %s. Используйте «Сохранить PNG»." % e,
                     "warning")

    def _busy(self, on):
        for b in self.buttons:
            b.config(state="disabled" if on else "normal")
        if on:
            # Clear on start, not on finish: the final 100% must stay visible
            # until the next operation begins.
            for bar in (self.pb, self.pb_conv, self.pb_an, self.pb_fw):
                bar["value"] = 0
        else:
            self._fw_pulse = False
            self.pb_fw.grid_remove()

    def _progress(self, done, total, el):
        if self.cancel.is_set():
            raise Cancelled()
        self.q.put(("progress", (done, total, el), None))

    def _conv_tick(self, pct, label):
        if self.cancel.is_set():
            raise ega_convert.Cancelled()
        self.q.put(("conv", (pct, label), None))

    def _an_tick(self, pct, label):
        if self.cancel.is_set():
            raise ega_analyze.Cancelled()
        self.q.put(("anprog", (pct, label), None))

    def _run(self, label, fn, quiet=False, log_done=True, lamp=None):
        # Hard interlock: set synchronously before anything else, so a second
        # invocation cannot slip in between the check and the thread start.
        if self._running or (self.worker and self.worker.is_alive()):
            if not quiet:
                messagebox.showwarning("Занято", "Дождитесь завершения текущей операции.")
            return
        self._running = True

        # .get() instead of []: a missing lamp must never wedge the UI.
        lm = self.lamps.get(lamp) if lamp else None

        self.cancel.clear()
        self._busy(True)
        self._t_start = time.time()
        self._warned = False
        self._lamp_set = set()
        self._last_bar = None
        if lm:
            lm.set("run", "выполняется…")
        if not quiet:
            self.log("=== %s ===" % label, "info")

        def target():
            try:
                fn()
                if lm and lamp not in self._lamp_set:
                    self.q.put(("lamp", (lamp, "ok", "готово"), None))
                if log_done:
                    self.q.put(("done", True, "%s: готово" % label))
                else:
                    self.q.put(("donequiet", True, "%s: готово" % label))
            except (Cancelled, ega_convert.Cancelled, ega_analyze.Cancelled):
                if lm:
                    self.q.put(("lamp", (lamp, "warn", "отменено"), None))
                self.q.put(("done", False, "%s: отменено" % label))
            except Exception as e:
                if lm:
                    self.q.put(("lamp", (lamp, "err", str(e)[:70]), None))
                # Operational errors are expected outcomes: a verify mismatch,
                # a missing file, a chip that did not answer. The message is the
                # whole story there, a traceback is just noise.
                # The classification itself is guarded: this handler must always
                # reach the "done" message, or the UI stays busy forever.
                try:
                    expected = (EgaFlashError, ega_convert.ConvertError)
                    an = getattr(ega_analyze, "AnalyzeError", None)
                    if an is not None:
                        expected = expected + (an,)
                    detail = str(e) if isinstance(e, expected) else traceback.format_exc()
                except Exception:
                    detail = traceback.format_exc()
                self.q.put(("log", detail, "error"))
                self.q.put(("done", False, "%s: %s" % (label, e)))
            finally:
                self._running = False

        try:
            self.worker = threading.Thread(target=target, daemon=True)
            self.worker.start()
        except Exception:
            self._running = False
            self._busy(False)
            self._t_start = None
            raise

    def _session(self):
        try:
            p = self.port()
        except Exception:
            p = find_port()

        last = None
        for attempt in range(4):
            if attempt:
                # After an MCU reset Windows re-enumerates the CDC device and
                # the COM number may change. Re-detect by VID/PID and retry.
                time.sleep(1.5)
                try:
                    p = find_port()
                except Exception:
                    pass
                self.log("повтор %d: пробую %s" % (attempt, p), "warning")

            self.log("открываю %s на %d бод..." % (p, MAGIC_BAUD), "info")
            try:
                dev = EgaFlash(p, baud=MAGIC_BAUD, log=lambda s: self.log(s, "info"))
            except EgaFlashError as e:
                last = e
                self.log("не открылось: %s" % e, "warning")
                continue

            self.log("порт открыт, опрашиваю JEDEC...", "info")
            try:
                info = dev.probe()
            except Exception as e:
                dev.close()
                last = e
                self.log("нет ответа: %s" % e, "warning")
                continue

            self.q.put(("chip", info, None))
            if self._fw_flashed:
                self._fw_flashed = False
                self._lamp("fw", "ok", "прошито, плата отвечает")
            return dev

        raise last if last else EgaFlashError("не удалось открыть порт")

    def _show_versions(self):
        self.log("EGA Tool %s" % TOOL_VERSION, "info")
        try:
            with open(resource_path("prebuilt_bin/manifest.txt"), "r",
                      encoding="utf-8-sig") as f:
                for line in f.read().splitlines():
                    if line.strip():
                        self.log("  firmware: " + line.strip(), "info")
        except Exception:
            self.log("манифест не найден — нормально при запуске из исходников", "info")

        for name, var in (("ffmpeg", self.ffmpeg_var),
                          ("прошивка", self.fw_var),
                          ("OpenOCD", self.cp_var)):
            p = self._clean_path(var.get())
            ok = bool(p) and os.path.isfile(p)
            self.log("  %s: %s  [%s]" % (name, p or "(пусто)",
                                         "OK" if ok else "НЕ НАЙДЕН"),
                     "info" if ok else "warning")

    def _on_close(self):
        self.cancel.set()
        self._persist()
        if self.dec:
            self.dec.close()
        self.root.destroy()

    # ---------------- operations ----------------

    def op_id(self):
        def job():
            with self._session() as dev:
                c = dev.chip
                self._lamp("dev", "ok", "%s, %d МБ" % (c["name"], c["bytes"] // MIB))
        self._run("Подключение", job, lamp="dev")

    def op_flash_mcu(self):
        fw = self._clean_path(self.fw_var.get())
        oo = self._clean_path(self.cp_var.get())
        if not os.path.isfile(fw):
            messagebox.showerror("Ошибка",
                                 "Файл прошивки не найден.\nУкажите unified_ega_*.bin "
                                 "из папки prebuilt_bin релиза.")
            return
        if not os.path.isfile(oo) or not os.path.basename(oo).lower().startswith("openocd"):
            found = find_openocd()
            if found:
                oo = found
                self.cp_var.set(found)
            else:
                messagebox.showerror(
                    "Ошибка",
                    "openocd.exe не найден.\nПоложите папку openocd рядом с программой "
                    "или укажите openocd.exe кнопкой Обзор.")
                return

        scripts = find_openocd_scripts(oo)
        if not scripts:
            messagebox.showerror(
                "Ошибка",
                "Рядом с openocd.exe не найден каталог scripts с target/ и interface/.\n"
                "Ожидаемая раскладка: openocd/bin/openocd.exe и openocd/scripts/.")
            return

        if not messagebox.askyesno("Подтверждение",
                                   "Прошить плату через ST-Link?\n%s" % os.path.basename(fw)):
            return
        self._persist()

        def job():
            self.q.put(("pulse", True, None))
            self.log("прошивка %s" % os.path.basename(fw), "info")
            self.log("openocd: %s" % oo, "info")
            self.log("scripts: %s" % scripts, "info")
            oo_dir = os.path.dirname(oo)
            old = os.environ.get("PATH", "")
            os.environ["PATH"] = oo_dir + os.pathsep + old
            try:
                # Braces protect spaces in the path from the Tcl parser;
                # forward slashes avoid escape interpretation.
                target = fw.replace("\\", "/")
                cmd = [oo, "-s", scripts,
                       "-f", "interface/stlink.cfg",
                       "-f", "target/stm32f4x.cfg",
                       "-c", "program {%s} 0x08000000 verify reset exit" % target]
                r = subprocess.run(cmd, capture_output=True, cwd=oo_dir, timeout=120,
                                   encoding="utf-8", errors="replace",
                                   creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                out = (r.stdout or "") + (r.stderr or "")
                for line in out.splitlines():
                    if line.strip():
                        self.log("  " + line, "info")
                # OpenOCD writes progress to stderr and can exit 0 after a
                # failed verify, so require the explicit confirmation.
                if r.returncode != 0 or "Verified OK" not in out:
                    raise EgaFlashError(
                        "OpenOCD не подтвердил прошивку (код %d, Verified OK: %s)"
                        % (r.returncode, "да" if "Verified OK" in out else "нет"))
                self.q.put(("pulse", False, None))
                self._lamp("fw", "ok", "прошито, %d КБ" % (os.path.getsize(fw) // KIB))
                self.log("плата прошита", "success")
                self.log("жду переэнумерацию USB (3 с)...", "info")
                time.sleep(3.0)
                self.q.put(("refresh", None, None))
                self._fw_flashed = True
                self._lamp("fw", "warn", "перезагрузите плату")
                self.log("ВАЖНО: перезагрузите плату или переподключите USB, "
                         "иначе следующее открытие порта может зависнуть.", "warning")
            finally:
                os.environ["PATH"] = old
                self.q.put(("pulse", False, None))
        self._run("Прошивка платы", job, lamp="fw")

    def op_selftest(self):
        def job():
            with self._session() as dev:
                r = dev.selftest()
                for k in ("sr_before", "sr_wren", "sr_cmd", "sr_wait"):
                    self.log("%-10s %02X" % (k, r[k]), "info")
                self.log("readback   %s" % r["readback"].hex(), "info")
                if not r["erased"]:
                    self._lamp("mem_test", "err", "сектор не стёрт")
                    raise EgaFlashError("сектор не стёрт")
                self._lamp("mem_test", "ok", "цепочка исправна")
                self.log("цепочка стирания исправна", "success")
        self._run("Тест стирания", job, lamp="mem_test")

    def op_erasedbg(self):
        def job():
            with self._session() as dev:
                r = dev.erase_trace()
                for k in ("sr_before", "sr_wren", "sr_cmd", "sr_wait"):
                    self.log("%-10s %02X" % (k, r[k]), "info")
                self.log("readback   %s" % r["readback"].hex(), "info")
                empty = (r["sr_before"] == 0 and r["sr_wren"] == 0
                         and r["sr_cmd"] == 0 and r["sr_wait"] == 0
                         and r["readback"] == b"\x00\x00\x00\x00")
                if empty:
                    self._lamp("mem_trace", "idle", "записи ещё не было")
                    self.log("трасса пуста: стираний в этой сессии не было. "
                             "Это нормально до первой записи.", "info")
                    return
                if r["erased"]:
                    self._lamp("mem_trace", "ok", "последнее стирание успешно")
                    self.log("стёрт", "success")
                else:
                    self._lamp("mem_trace", "err", "последнее стирание НЕ прошло")
                    self.log("НЕ стёрт", "error")
        self._run("Диагностика последней записи", job, lamp="mem_trace")

    def op_open_folder(self):
        d = os.path.join(base_path(), "build_output")
        os.makedirs(d, exist_ok=True)
        if sys.platform == "win32":
            os.startfile(d)
        else:
            subprocess.Popen(["xdg-open", d])

    def op_convert(self):
        mp4 = self._clean_path(self.mp4_var.get())
        ff = self._clean_path(self.ffmpeg_var.get())
        self.mp4_var.set(mp4)
        self.ffmpeg_var.set(ff)

        if not os.path.isfile(mp4):
            messagebox.showerror("Ошибка", "MP4 не найден:\n%s" % (mp4 or "(пусто)"))
            return

        if not (os.path.isfile(ff) or shutil.which(ff)):
            found = find_ffmpeg()
            if found:
                ff = found
                self.ffmpeg_var.set(found)
                self.log("ffmpeg: сохранённый путь недоступен, найден %s" % found, "warning")
            else:
                messagebox.showerror(
                    "Ошибка",
                    "ffmpeg не найден.\nПроверен путь:\n%s\n\n"
                    "Укажите ffmpeg.exe кнопкой «Обзор»." % (ff or "(пусто)"))
                return
        mode = self.mode_var.get()
        out = os.path.join(base_path(), "build_output",
                           "video_sd_hq.bin" if mode == "sd" else "video_full.bin")
        try:
            maxf = int(self.maxf_var.get())
        except ValueError:
            maxf = 0
        opts = dict(ffmpeg=ff, title=self.title_var.get(),
                    threshold=int(self.thr_var.get()), invert=self.invert_var.get(),
                    denoise=self.denoise_var.get(), scale=self.scale_var.get(),
                    dither=self.dither_var.get(), max_frames=maxf)
        self._persist()

        def job():
            info = ega_convert.convert(mp4, out, mode, progress=self._conv_tick,
                                       log=lambda m: self.log(m, "info"),
                                       cancel=self.cancel.is_set, **opts)
            self.file_var.set(info["path"])
            self.cfg["bin"] = info["path"]
            self.log("файл: %s" % info["path"], "success")
            mb = info["size"] / MIB
            self.q.put(("convinfo", "%s  %.2f МБ  %d кадров  %.2f fps"
                        % (os.path.basename(info["path"]), mb,
                           info["frames"], info["fps"]), None))
            if mode == "flash" and self.chip:
                if info["size"] > self.chip["bytes"]:
                    self._lamp("conv", "err", "%.2f МБ — больше памяти платы" % mb)
                    self.log("ВНИМАНИЕ: файл больше памяти платы", "warning")
                else:
                    self._lamp("conv", "ok", "%.2f МБ, %d кадров, влезает"
                               % (mb, info["frames"]))
                    self.log("в память платы помещается (%.1f%%)"
                             % (100.0 * info["size"] / self.chip["bytes"]), "success")
            else:
                self._lamp("conv", "ok", "%.2f МБ, %d кадров" % (mb, info["frames"]))
            if mode == "sd":
                self.log("для SD: скопируйте файл на карту, запись в память не нужна", "info")
        self._run("Конвертация", job, lamp="conv")

    def _frame_bytes(self, i):
        idx = self.an["index"]
        n = self.an["header"]["frames"]
        end = idx[i + 1] if i + 1 < n else self.an["header"]["audio_start"]
        return end - idx[i]

    def op_analyze(self):
        p = self.file_var.get()
        if not os.path.isfile(p):
            messagebox.showerror("Ошибка", "Выберите .bin (после конвертации поле заполняется само)")
            return

        def job():
            if self.dec:
                self.dec.close()
                self.dec = None
            r = ega_analyze.analyze(p, deep=True, progress=self._an_tick,
                                    cancel=self.cancel.is_set)
            self.an = r
            h, s = r["header"], r["stats"]
            lines = [
                ("магия      %08X  %s" % (h["magic"], h["profile"]), None),
                ("название   %s" % h["title"], None),
                ("кадров     %d   index[0] %d" % (h["frames"], r["index"][0]), None),
                ("audio_start %d   samples %d   q_flags %d"
                 % (h["audio_start"], h["samples"], h["q_flags"]), None),
                ("байт на кадр: min %d  max %d  avg %.1f  пустых %d"
                 % (s["min_frame"], s["max_frame"], s["avg_frame"], s["empty_frames"]), None),
                ("видео %.2f МБ   аудио %.2f МБ (ожидается %.2f МБ)"
                 % (s["video_bytes"] / MIB, s["audio_bytes"] / MIB,
                    s["expected_audio"] / MIB), None),
            ]
            if s["trailing"] > 4096:
                lines.append(("за контейнером %.2f МБ — вероятно дамп всего чипа"
                              % (s["trailing"] / MIB), "warn"))
            if r["issues"]:
                lines.append(("ПРОБЛЕМЫ:", "err"))
                lines += [("  " + x, "err") for x in r["issues"][:12]]
                self._lamp("an", "err", "%d проблем" % len(r["issues"]))
            else:
                lines.append(("ПРОБЛЕМЫ: нет", "ok"))
                self._lamp("an", "ok", "структура верна, %d кадров" % h["frames"])

            self.q.put(("aninfo", lines, None))
            for text, tag in lines:
                self.log("анализ: " + text,
                         {"ok": "success", "err": "error", "warn": "warning"}.get(tag, "info"))

            d = ega_analyze.Decoder(p, h, r["index"], progress=self._an_tick,
                                    cancel=self.cancel.is_set)
            self.dec = d
            self.q.put(("anready", h["frames"], None))
            mid = h["frames"] // 2
            bm = d.frame(mid)
            self.q.put(("preview", (mid, ega_analyze.to_png(bm, 2),
                                    d.last_tiles, self._frame_bytes(mid)), None))
        self._run("Анализ", job, lamp="an")

    def _goto(self, idx):
        if not self.dec:
            return
        n = self.an["header"]["frames"]
        idx = max(0, min(n - 1, idx))

        def job():
            bm = self.dec.frame(idx)
            self.q.put(("preview", (idx, ega_analyze.to_png(bm, 2),
                                    self.dec.last_tiles, self._frame_bytes(idx)), None))
        self._run("Кадр %d" % idx, job, quiet=True, log_done=False)

    def op_goto(self):
        try:
            self._goto(int(self.frame_var.get()))
        except (ValueError, tk.TclError):
            pass

    def op_step(self, d):
        if self.dec:
            self._goto(self.dec.at + d)

    def op_frac(self, f):
        if self.dec:
            self._goto(int((self.an["header"]["frames"] - 1) * f))

    def op_save_png(self):
        if not self.dec:
            messagebox.showerror("Ошибка", "Сначала выполните анализ")
            return
        idx = self.dec.at
        p = filedialog.asksaveasfilename(defaultextension=".png",
                                         filetypes=[("PNG", "*.png")],
                                         initialfile="frame_%d.png" % idx)
        if not p:
            return

        def job():
            bm = self.dec.frame(idx)
            with open(p, "wb") as f:
                f.write(ega_analyze.to_png(bm, 2))
            self.log("PNG: %s" % p, "success")
        self._run("Сохранение PNG", job, quiet=True, log_done=False)

    def op_write(self):
        p = self.file_var.get()
        if not os.path.isfile(p):
            messagebox.showerror("Ошибка", "Выберите .bin")
            return
        if not messagebox.askyesno("Подтверждение",
                                   "Записать %s в память платы?\nТекущее содержимое "
                                   "будет перезаписано." % os.path.basename(p)):
            return
        data = open(p, "rb").read()

        def job():
            with self._session() as dev:
                t0 = time.time()
                dev.write(data, self._progress)
                self.log("записано %d байт за %.1f с" % (len(data), time.time() - t0), "success")
                self._lamp("io", "run", "сверка…")
                self.log("сверка...", "info")
                errors, first = dev.verify(data, self._progress)
                if errors:
                    self._lamp("io", "err", "%d расхождений" % errors)
                    raise EgaFlashError("%d расхождений, первое на %d" % (errors, first))
                self._lamp("io", "ok", "записано и сверено, %.2f МБ" % (len(data) / MIB))
                self.log("сверка OK", "success")
        self._run("Запись в память платы", job, lamp="io")

    def op_verify(self):
        p = self.file_var.get()
        if not os.path.isfile(p):
            messagebox.showerror("Ошибка", "Выберите .bin")
            return
        data = open(p, "rb").read()

        def job():
            with self._session() as dev:
                errors, first = dev.verify(data, self._progress)
                if errors:
                    self._lamp("io", "err", "%d расхождений" % errors)
                    raise EgaFlashError("%d расхождений, первое на %d" % (errors, first))
                self._lamp("io", "ok", "совпадает, %d байт" % len(data))
                self.log("все %d байт совпадают" % len(data), "success")
        self._run("Сверка", job, lamp="io")

    def op_dump(self):
        p = filedialog.asksaveasfilename(defaultextension=".bin",
                                         filetypes=[("BIN", "*.bin")],
                                         initialfile="flash_backup.bin",
                                         title="Сохранить содержимое памяти платы")
        if not p:
            return

        def job():
            with self._session() as dev:
                d = os.path.dirname(os.path.abspath(p))
                if d:
                    os.makedirs(d, exist_ok=True)
                tmp = p + ".partial"
                try:
                    with open(tmp, "wb") as f:
                        def sink(off, data):
                            if self.cancel.is_set():
                                raise Cancelled()
                            f.write(data)
                        n = dev.dump(0, sink, self._progress)
                except BaseException:
                    self.log("незавершённый дамп оставлен как %s" % tmp, "warning")
                    raise
                os.replace(tmp, p)
                self._lamp("io", "ok", "считано %.2f МБ" % (n / MIB))
                self.log("считано %d байт в %s" % (n, p), "success")
        self._run("Чтение памяти платы", job, lamp="io")

    def op_export_sd(self):
        src = self.file_var.get()
        if not os.path.isfile(src):
            messagebox.showerror("Ошибка", "Нет .bin для копирования. Сначала конвертируйте.")
            return
        stem = "".join(c for c in self.title_var.get().upper() if c.isalnum())[:8] or "VIDEO"
        dst = filedialog.asksaveasfilename(defaultextension=".BIN",
                                           filetypes=[("BIN", "*.bin *.BIN")],
                                           initialfile=stem + ".BIN",
                                           title="Скопировать на SD-карту")
        if not dst:
            return

        def job():
            total = os.path.getsize(src)
            done = 0
            tmp = dst + ".partial"
            try:
                with open(src, "rb") as fi, open(tmp, "wb") as fo:
                    while True:
                        if self.cancel.is_set():
                            raise Cancelled()
                        chunk = fi.read(MIB)
                        if not chunk:
                            break
                        fo.write(chunk)
                        done += len(chunk)
                        self.q.put(("ioconv", (100.0 * done / total,
                                               "копия %.1f МБ" % (done / MIB)), None))
            except BaseException:
                self.log("незавершённая копия оставлена как %s" % tmp, "warning")
                raise
            os.replace(tmp, dst)
            self._lamp("io", "ok", "скопировано %.2f МБ на SD" % (total / MIB))
            self.log("скопировано %.2f МБ в %s" % (total / MIB, dst), "success")
        self._run("Копия на SD", job, lamp="io")


if __name__ == "__main__":
    setup_error_logging()
    import signal

    def _sigint(sig, frm):
        print("\ninterrupted", flush=True)
        os._exit(130)

    signal.signal(signal.SIGINT, _sigint)
    root = tk.Tk()
    App(root)
    root.mainloop()
