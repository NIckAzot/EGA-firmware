# EGA-firmware - monochrome video and text display on STM32F407

Plays video (including "Bad Apple!!!") on vintage MDA/EGA monitors and renders
text received over USB on the same screen. The video signal is generated in
real time on GPIO; audio goes to an I2S DAC. The system is self-contained:
monitor, speaker, power supply.

A single firmware image, `ega_unified`, combines the player (SD card + external
SPI Flash), the USB text display, and Flash programming over USB.

**Full documentation in Russian: [README.md](README.md).** It carries the complete
container format, USB protocol, memory layout, measurement results and the
reasoning behind each design decision. This file contains the complete safety
section and a technical summary.

> **Read the safety section before building.** This project interfaces with
> vintage CRT monitors and requires prior electronics experience.

---

## Safety, Required Skills, and Disclaimer

**WARNING! RISK OF ELECTRIC SHOCK AND EQUIPMENT DAMAGE.**

This project is intended strictly for electronics hobbyists and engineers with
prior experience. It is neither a commercial off-the-shelf product nor a
beginner-friendly kit. Assembly errors, disregard for electrical safety rules,
or improper output signals can result in severe personal injury, electric shock,
fire, or irreversible damage to vintage hardware.

### 1. Required Skills

Building and safely bringing up this device requires the ability to read
schematics and solid soldering skills (including SMD components). Even when
using a pre-assembled development board, you will need to:

- desolder and resolder a Flash memory IC in an SOP-8 (208 mil) package;
- wire and solder the Reset line for an ST-Link programmer;
- solder passive components (resistors, capacitors), a level-shifter IC,
  an I2S module, and user controls.

### 2. High Voltage and Working with CRT Monitors

- **Do not open the monitor unless necessary.** Normal assembly, setup, and
  operation of this device do not require opening the CRT monitor - all
  connections and measurements are performed strictly on the safe, low-voltage side.
- **Lethal voltages inside CRT monitors.** If you choose to service or repair a
  monitor, be aware that mains voltage (~110-240 V AC), high-voltage power supply
  capacitors (300-400 V DC), and the CRT anode voltage (15-30 kV) are present
  inside the enclosure. Mains voltage disappears when the cord is unplugged, but
  the supply capacitors hold their charge for minutes, and the CRT itself acts as
  a capacitor that can retain a lethal charge for hours or days. Never open the
  casing unless you are trained to safely discharge the CRT anode and filter
  capacitors.
- **Pre-power inspection.** Vintage hardware often suffers from degraded
  components. Before plugging an old CRT monitor into the mains, inspect the
  power cord, insulation, casing, and power supply circuitry for physical integrity.
- **Mains galvanic isolation.** During debugging, power the vintage monitor
  through an isolation transformer (1:1): some vintage models, particularly TV
  sets and certain terminals, feature a "hot" chassis connected directly to the
  mains live wire, and the supply topology often cannot be verified from
  documentation. A reputable external 5 V power supply for the microcontroller
  already provides galvanic isolation from the mains - additional isolation on
  the low-voltage rail is unnecessary.

### 3. Assembly, ESD Protection, and Cold Checks

- **Avoid solderless breadboards.** Reliable connections are critical for sync
  signal integrity. Assemble the circuit on a proper PCB or a soldered perfboard.
- **ESD protection.** When handling the microcontroller and Flash memory ICs,
  wear an anti-static wrist strap grounded strictly through a 1 MΩ safety
  resistor (this resistor is mandatory to protect you in case of accidental
  contact with live mains). The strap is for work on de-energized circuits.
  Do not wear a grounded strap while working inside live equipment, especially
  with a non-isolated hot chassis: it creates a current path through your body.
- **Interface isolators (optional).** If using a USB isolator between the board
  and your PC, choose a model supporting Full-Speed (12 Mbps) - inexpensive
  Low-Speed (1.5 Mbps) isolators will prevent the USB CDC device from enumerating.
  For SWD isolators, verify that the supported clock frequency matches your
  programmer settings.
- **Mandatory "cold" check.** After soldering and before applying any power,
  thoroughly check all traces and connections with a multimeter for short
  circuits, reverse polarity, and cold solder joints.

### 4. Oscilloscope Measurements and First Power-Up

- **Oscilloscope ground reference.** The ground clip of a standard benchtop
  oscilloscope probe is tied directly to mains protective earth. Connecting it
  to the chassis of a device plugged into the mains without an isolation
  transformer will cause a direct short circuit through the earth ground loop.
- **Safe measurement zone.** All routine measurements for this project are taken
  on the low-voltage side (5 V rail, buffer IC outputs) and are safe when using
  a properly isolated power supply.
- **MDA/EGA video input protection.** Vintage MDA and EGA monitors lack built-in
  protection against out-of-spec input signals - glitches or incorrect
  horizontal/vertical sync frequencies can permanently damage the monitor's
  deflection and sync circuitry. Before connecting the monitor, always verify
  (e.g., with an oscilloscope) that the board outputs the correct voltage levels
  and sync timings on the proper connector pins.

### Legal Disclaimer

All schematics, firmware, documentation, and materials in this repository are
provided "AS IS" for educational and informational purposes only.

The author assumes no liability or responsibility for any direct, indirect,
incidental, or consequential damages, including but not limited to:

- electric shock, burns, or other personal injuries sustained while building,
  testing, or operating the device;
- damage to microcontrollers, programmers, test equipment, personal computers,
  or vintage monitors;
- property damage or fire resulting from assembly mistakes, faulty components,
  or failure to follow electrical safety precautions.

By building or using this project, you acknowledge that you possess the necessary
technical competence, understand all associated risks, and assume full
responsibility for your actions and safety.

---

## Compatibility: tested on one monitor only

Development and all measurements were done with a **single monitor - a
monochrome IRIS C16** (MDA/EGA class). No documentation or service manual for it
could be found, and no other monitor with a similar interface was available.

This means the timings and polarities are tuned to one unit. Actual scanout:

    line period      45.7738 us   (3845 / 84 MHz)
    HSYNC            active high, 11.369 us wide (955 / 84 MHz)
    VSYNC            active low, 13 lines
    lines per frame  372 total, 350 visible, 22 blanked
    frame            17.028 ms -> 58.73 Hz
    active video     30.18 us for 320 px -> 94.3 ns/px
    levels           TTL, through 74HCT125

Another monitor may require different timings, sync polarity, or video level.
Working out of the box on it is not guaranteed.

### Testing invitation

If you have a monitor with a TTL input (MDA, EGA, industrial monochrome), please
try it and report what happened. Useful details:

- monitor model and connector type;
- pinout and sync type;
- what is displayed: POST, menu, playback, text mode;
- whether it syncs, whether the image is stable, what exactly is wrong;
- if you have a scope - HSYNC/VSYNC/VIDEO captures; the harness (for DHO804)
  is in `tools/`. For a different scope you may need to adapt or write your own
  script.

A negative result is a result too: it maps the limits of compatibility.
GitHub issues are the best place.

---

## Hardware summary

STM32F407VET6, LQFP-100, 168 MHz, 128 KB SRAM + 64 KB CCM.
Devebox ver:V4.0 development board. External SPI NOR Flash with JEDEC
auto-detection (tested on W25Q128JV, 16 MB), SD card over 4-bit SDIO,
PCM5102 audio DAC on I2S2.

Current build usage: RAM 93.7 %, Flash 20.5 %.

The STM32 runs on 3.3 V logic. A 74HCT125 level shifter is required for the
monitor's 5 V side; place it close to the monitor connector. Pin numbers are
per the LQFP-100 datasheet.

| Signal | Pin | Configuration |
|:--|:--|:--|
| HSYNC | PB6 | AF2, TIM4_CH1, hardware timer OC |
| VSYNC | PB7 | GPIO output, driven in the frame line window |
| VIDEO | PB8 | GPIO output, bit-banged in the TIM4 ISR via BSRR |
| Button | PA0 | input pull-up, shorts to GND |
| Mode | PA1 | input pull-up: HIGH = text display, LOW = player |
| I2S2 LRCK | PB12 | AF5 |
| I2S2 BCK | PB13 | AF5 |
| I2S2 DIN | PB15 | AF5 |
| Flash SCK | PB3 | AF5, SPI1 |
| Flash MISO | PB4 | AF5, SPI1 |
| Flash MOSI | PB5 | AF5, SPI1 |
| Flash CS | PA15 | GPIO output |
| SDIO D0..D3 | PC8..PC11 | AF12, 4-bit mode |
| SDIO CK | PC12 | AF12 |
| SDIO CMD | PD2 | AF12 |
| USB DM / DP | PA11 / PA12 | OTG_FS Full-Speed CDC |
| SWDIO / SWCLK | PA13 / PA14 | ST-LINK |

All three video signals share GPIOB - short traces, common ground plane,
less cross-coupling.

Series resistors at the buffer outputs: **VIDEO 100 ohm, HSYNC and VSYNC 33 ohm**.
At 33 ohm the monitor's video input drew 16.7 mA average and 27.8 mA peak,
exceeding the 74HCT125 absolute maximum of 25 mA per output. At 100 ohm the
current is 6.2 mA average, the level is ~3.5 V with 1.5 V of margin above the
2.0 V TTL threshold, and the 49.8 ns edge settles to 98.5 % within one 94.3 ns
pixel. A level below 4.5 V here is the chosen operating point, not a fault.
Raising all three lines to 100 ohm previously broke sync; keep syncs at 33 ohm.

Decoupling: 100 nF per VDD/VSS pair, 10 uF at the LDO input, 470 uF x 10 V
between 5V and GND. The PCM5102 requires 5 V; it does not work from 3.3 V.

### Power: an external supply is mandatory

Normal operation is from an external 5.05.3 V supply. From USB alone the buffer
supply pin sits at ~4.6 V, and with SD + audio load the projected sag falls below
the 74HCT125 recommended minimum of 4.5 V. The USB branch is a fallback for
debugging only.

**WARNING.** To safely use the USB port while an external supply is connected,
an automatic power selector (ORing) is mandatory. It disconnects the USB rail
and protects the host port. Implementation: P-channel MOSFET (AO3401A / SI2301),
source to the +5V_SYS rail, drain to USB +5V, gate to the external supply,
10 kΩ gate-to-GND. An SS14 diode from the external supply to the rail. The
board's stock polyfuse was removed - it contributed a significant drop.
Rds(on) ~60 mΩ gives 6 mV at 100 mA versus 0.3 V for a diode.

Verified: unplugging USB changes neither voltage nor current - there is no
backfeed into the PC port (before the fix, 50 mA flowed back). Grounds must be
common. Never exceed 5.5 V at the buffer supply pin. A 47 Ω load test
(~208 mA total) passed with no sag.

With external power, unplugging USB no longer resets the core - use the RESET
button.

---

## Modes

Selected once at startup by the level on PA1.

| PA1 | Mode |
|:--|:--|
| HIGH | text display: bytes arrive over USB CDC and are rendered |
| LOW | player: POST, source menu, playback |

The player picks the source **by the container magic**, not by the physical slot.
A `BAPP` file that happens to be on the SD card plays with the compact audio
profile, and a `BAHQ` file plays in HQ, even if both sit on the same card.

| Profile | Medium | Magic | Video | Audio |
|:--|:--|:--|:--|:--|
| FLASH | external SPI NOR | `BAPP` | 320x240, 1 bpp, 8x8 delta tiles | IMA ADPCM 4-bit, 8 kHz, mono |
| SD HQ | SD card, SDIO + FatFS | `BAHQ` | same + optional dithering | PCM16 LE, 48 kHz, mono |

Approximate size for a 3.5 min clip: FLASH ~8 MB, SD HQ ~27 MB.

The 320x240 frame is stretched to the full 350-line raster by the decoder using
a precomputed `row_ofs[241]` table. Audio is mono in both profiles and duplicated
to both I2S channels; true stereo is not implemented.

Button PA0: short press pauses/resumes, long press returns to the file list.
With no card present the player falls back to Flash automatically and offers a
RECHECK entry; hot-inserting a card and choosing RECHECK picks up SD without
a reboot.

### The text mode is a remote display, not a terminal

The host sends bytes, the device draws them. There is no keyboard input, no
session, and no scrollback - only the current screen is visible. Use cases:
status panel, mirror of another device's serial console, ambient dashboard,
debug output from a second MCU on a large monitor.

### PROG_FLASH: PC exchange

Opened over the same USB CDC port. Opening the port at **31337 baud** signals the
firmware to enter exchange mode. It works only from the root menu (PA1 = LOW);
in other modes the request stays pending until you return to the menu.

---

## PC tool

`tools/ega_tool.py` - tkinter GUI, dark amber theme. Blocks follow the real
workflow order, each with its own status lamp, so the result is visible without
scrolling to the log.

    1 Device        port, chip identification by JEDEC
    2 Flash MCU     SWD via OpenOCD, once per board
    3 Memory check  erase self-test, last-write diagnostics
    4 Convert       MP4 -> .bin, FLASH or SD HQ
    5 Analyze       container check, preview any frame
    6 Exchange      write / verify / read back / copy to SD
    7 Log

Wording: **.bin** is the file on the computer, **board memory** is the chip on
the device. Button names state the direction explicitly.

Flashing uses **OpenOCD** (GPL-2.0-or-later), which ships with the release.
STM32CubeProgrammer is no longer needed and is not redistributed: its license
restricts use to ST devices and forbids subjecting it to copyleft terms.

After flashing, reset the board or replug USB, otherwise the next port open may
hang. The tool retries and re-resolves the port by VID/PID.

**FFmpeg is not included.** Download it yourself, see `docs/FFMPEG_SETUP.md`.
Any build works, including LGPL ones.

### USB CDC protocol

The device is identified by VID/PID `0483:5740`.

| Command | Reply | Action |
|:--|:--|:--|
| `I` | 3 bytes | JEDEC ID |
| `S` + u32 |  | announce transfer size for the progress bar |
| `C` | `O`, `D` | reset address |
| `W` + 256 B | `K` / `E` | write block, `E` = erase/program error |
| `R` | 256 B | read, address += 256 |
| `P` | `O`, 2 B, `K` | patch wash/stats in the header |
| `T` | 8 B | erase self-test on a free sector |
| `U` | 8 B | trace of the last erase during a write |

Reads are pipelined, 8 commands per batch to match the device's transmit queue
depth. Throughput on W25Q128JV (16 MB): read and verify ~370 KB/s, write
~60 KB/s - dominated by 1984 sector erases at 45 ms each, not by the bus.

---

## Build

    pio run -e ega_unified -t size
    pio run -e ega_unified -t upload

Release folder and standalone exe:

    powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\make_release.ps1 -WithSamples
    Set-Location <release folder>     # defaults to ..\release next to the repo
    pyinstaller ega_tool.spec

`make_release` produces the `.bin` with objcopy (PlatformIO does not generate it),
writes `manifest.txt` with the tag, commit and tree-cleanliness flag, stages
OpenOCD with its licenses, and **refuses to package** a firmware whose ISR landed
in the known-bad alignment slot.

PlatformIO environments: `ega_unified` is active, `usb_monitor` is a separate
debug build of an earlier stage. The other environments and their sources live
in `legacy/` and are not part of the release.

### The build uses -Os, not -O0

The platform appends `-Os` **after** user flags, so it overrides any `-O0` in
`build_flags`. This was verified: removing `-O0` produced a byte-identical image.
All `nop` calibration and all measurements refer to `-Os`. Switching to a real
`-O0` requires `build_unflags = -Os -O0` plus full re-calibration of the delays.

---

## Known limitations

### Residual line displacement

Measured with a Rigol DHO804 on a paused white frame at 6.4 ns sample interval.
The amount of line-window displacement depends on the ENTRY alignment of
`TIM4_IRQHandler` inside a 128-bit flash line.

    entry mod 16 = 4 or 8   residue 13..32 ns   (0.14..0.34 px)
    entry mod 16 = 0 or 12  residue 45..70 ns   (0.48..0.75 px), visible

Mechanism: the 10-`nop` delay block sits at ISR+0x150, and 0x150 mod 16 = 0, so
its position inside the flash line equals the entry alignment. The line boundary
falls after the 8th / 6th / 4th / 2nd nop for entry 0 / 4 / 8 / 12.

The rule holds across nine measurements. An earlier rule based on the branch
target fitted six builds by coincidence: target correlated with entry there. It
broke on entry 12 / target 4, where the target looked clean but the trace showed
45..64 ns and five bands.

The event period is 1 ms, the USB Full-Speed frame: intervals between displaced
lines are multiples of 1 ms / 45.7738 us = 21.847 lines, giving ~16 bands per
visible frame that slowly drift upward because of the fractional part.

The release sits in the clean slot. `tools/check_isr_align.py` fails the build on
a bad entry alignment. **This is a guard, not a cure:** any code-size change
upstream in the link order can shift the ISR, so check the paused white frame
after every firmware edit.

A structural even/odd alternation of about 12 ns (0.13 px) remains - a consequence
of bit-banged output with `nop` delays. On a white field it sits at the edge of
perception. The durable fix for both effects is timer + DMA scanout.
Details and the measurement table: `docs/ALIGNMENT_STUDY.md`.

### Menu instability (fixed in 4.0.1)

The cause was found by timing with DWT: `menu_draw` rendered straight into the
buffer that IS the scanout in menu mode. A full pass took 3903 us = 85 lines, of
which 63 fell inside the active raster. Writing identical bytes over identical
ones is invisible, so the menu looked stable while the race was real; only the
moving selection marker could flicker.

Fixed: rendering goes to an off-screen buffer, the frame is queued, and the main
loop performs the handoff - exactly as the other modes already did. The wait that
wrote to IWDG on APB1 was removed as well: that write storm itself delayed TIM4
entry and shifted whole lines.

Residual: faint single-line artifacts on button presses over changing content.
Cosmetic, does not affect playback.

### Other

- Tested on one monitor, see Compatibility.
- The `FPS` counter reflects player pacing, not the source clip's frame rate.
  Occasional `SKIP` on heavy scenes is acceptable.
- POST shows 21 lines - the limit of a 350-line canvas with 16 px glyphs and a
  10 px offset. Scrolling is disabled by raising `PLAYER_POST_SCROLL_AFTER` to 21.
- The standalone exe extracts its payload to a temp folder on every launch, so
  the first window takes a few seconds.

---

## Changelog

### 4.0.1

- Conversion: ffmpeg delivers rawvideo gray directly; the x264 intermediate is
  gone. The binarization threshold is measured on the original frame, not on a
  re-encoded one.
- Menu: rendering goes to an off-screen buffer with the handoff in the main loop.
  Previously `menu_draw` drew straight into the scanout: 85 lines of work, 63 of
  them under the beam.
- Removed the frame wait that wrote to IWDG on APB1 - that write storm itself
  delayed TIM4 entry and shifted whole lines.
- SPI Flash exchange: status polling is spaced out, and the erase wait now pauses
  between polls instead of reading the register continuously.
- Decoder: a tile's bounds are checked before it is consumed. A truncated or
  foreign `.bin` no longer walks the pointer past the buffer.
- PROG_FLASH: the progress bar reaches 100% - the last page is usually partial
  and never landed on a 64 KB boundary.
- PC tool: expected errors show a message instead of a traceback; fixed a temp
  directory leak and a crash in the error handler itself.
- Build guard: the rule uses the ISR entry alignment instead of the branch
  target, confirmed across both measurement series. `docs/ALIGNMENT_STUDY.md`
  is updated.

### 4.0.0

First public release.

---

## Repository layout

| Path | Purpose |
|:--|:--|
| `src/EGA_Unified/` | active firmware: `unified_main.c`, `player_engine.c`, `player_text.c`, `boot_post.c`, `button.c` |
| `src/EGA_Unified/media/` | SD and external Flash backends |
| `src/EGA_Unified/sdio/` | SDIO driver with DMA |
| `src/EGA_Unified/fatfs/` | FatFS, including `ffunicode.c` for LFN |
| `src/USB_Monitor/` | USB stack and text renderer, part of `ega_unified` |
| `legacy/` | earlier stages: SD player, UART flasher, USB stream. Not built, not released |
| `tools/` | PC tool, measurement harness, build guard |
| `docs/` | measurement results and setup instructions |

Raw oscilloscope traces and ELF images are not committed: only results go into git.

---
---

## Credits and related projects

This project grew out of the idea demonstrated in
**[ZX-80/ArduinoMDADriver](https://github.com/ZX-80/ArduinoMDADriver)** —
generating a monochrome MDA signal from a microcontroller. Early stages used
some of its approaches and code fragments as a starting point. The platform
later moved to STM32F407 and the video path, player, PC exchange and tooling
were written from scratch, so by now the code overlap may be zero — but the
idea and the initial push came from there. The original is MIT, as is this
project.

The ArduinoMDADriver author wrote about moving to a Raspberry Pi Pico: two
cores, one for serial I/O, the other generating video through the PIOs, up to
a Hercules clone on a single MCU. The fork
**[daisyUniverse/Pico-MDA-Driver](https://github.com/daisyUniverse/Pico-MDA-Driver)**
started in that direction but was never brought up.

We went down that road and can share the outcome: **PIO-based scanout on the
Pico did not give us the stability we needed.** Bus width and jitter during
memory accesses made per-pixel delays hard to hold. We ended up with TIM4 and
bit-banged GPIO output from the interrupt, with frame buffers and the stack in
CCM — DMA cannot reach CCM, which removed the arbitration that caused the
twitching. Measurements: `docs/ALIGNMENT_STUDY.md`.

This is not a verdict on the Pico: careful bus and clock work might get there.
But a straightforward implementation did not work for us, and that is useful
to know for anyone taking the same route.

## License

MIT, see `LICENSE`. Use, modify, distribute and sell without restriction; the
only condition is to keep the license text. The software is provided "AS IS",
without warranty.

Third-party components remain under their own licenses; the full list and texts
are in `THIRD_PARTY_LICENSES.md`. In particular, OpenOCD ships under
GPL-2.0-or-later together with its licenses and build scripts in `distro-info`,
and FFmpeg is not included in the distribution.

| Component | License | Role |
|:--|:--|:--|
| OpenOCD (xPack) | GPL-2.0-or-later | SWD flashing |
| FFmpeg | LGPL v2.1+ / GPL v2+ | video/audio conversion, downloaded separately |
| FFmpeg inside OpenCV | LGPL v2.1 | DLL bundled with opencv-python |
| FatFs (ChaN) | BSD-style | SD filesystem |
| STM32 HAL / CMSIS | ST Universal Software License | drivers |
| STM32 USB Device Library | ST Universal Software License | USB CDC stack |
| Python | PSF License v2 | PC tooling |
| OpenCV | Apache 2.0 / BSD-3 | frame processing |
| NumPy | BSD-3 | numerics |
| PySerial | BSD-3 | COM port |
| PyInstaller | GPL-2.0 with bundling exception | exe packaging |
| PlatformIO | Apache 2.0 | build environment |

These licenses apply only to the respective components and do not extend to the
rest of the project's code.
