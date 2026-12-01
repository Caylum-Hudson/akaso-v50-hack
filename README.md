# AKASO V50 Pro Open Firmware & 12-Bit RAW Video Lab

Reverse-engineering and custom ARM32 firmware injection for the **AKASO V50 Pro** action camera (**iCatch V50 / SPCA6500 SoC**, ThreadX Cortex-A7, **Panasonic MN34110** 14 MP CMOS sensor, **InvenSense ICG-20660** 3-axis gyroscope).

Stock firmware is locked to JPEG stills and 8-bit H.264/H.265 video with heavy ISP sharpening, auto-exposure, and opaque EIS. This project unlocks **direct 12-bit linear Bayer RAW video streaming**, **deterministic manual Shutter & ISO control**, **synchronized per-frame millisecond timestamps + 3-axis gyro telemetry**, and **bit-exact 198.0 MHz UHS-I SDR104 SDIO (`64.78 MB/s` peak / `64.26 MB/s` 32 MB / `89.64 MB/s` readback / `63.30 MB/s` 64 MB sustained — 0 errors across 268M bits, +65.2% over stock, zero soldering)**.

---

## Key Hardware Milestones (All Verified on Real Camera)

| Capability | Stock `TJT12052018_V6` | Custom Lab Firmware (`L1–LE`) |
| :--- | :--- | :--- |
| **Still / Video Capture** | 8-bit ISP JPEG / H.264 / H.265 only | **4320×2416 12-bit linear RGGB Bayer RAW video** (`9.79 MB/frame`) & **2160×1216 8-bit Bayer** (`14.7 fps`) |
| **Manual Exposure** | Auto Exposure only (EV bias) | **Direct live Shutter (`expIdx`) + ISO (`agcIdx`) register control** (`AE=0`, mid-take exposure stepping) |
| **Exposure Linearity** | Tone-mapped / non-linear | **Verified `4.20×` linear RAW signal step** (`1.95 ms → 7.81 ms` @ locked ISO 200, `±0.05%` frame stability) |
| **Gyro & Timestamps** | Closed internal EIS | **Synchronized `sp5kOsTimeGet()` ms timestamp + live 16-bit ICG-20660 `(gx, gy, gz)` in every frame header** |
| **SD Card Bus Speed** | Hardcoded **99.0 MHz SDR50** (`39.2 MB/s`) | **Bit-exact `198.0 MHz` TRUE 1× SDR104 (`Q2 0xC9`, `drv=3`) → `64.78 MB/s` peak / `64.26 MB/s` write / `89.64 MB/s` read** (`0` bit errors / 32 MB, +65.2%) |
| **Available DDR3 RAM** | Hidden | **≥ 192 MB contiguous free DDR3** verified via `osMemAlloc` during live Video Preview |

---

## Verified 12-Bit Linear Bayer RAW & Direct Manual Exposure

Captured in a single continuous take (`LAB_000.RVD`, build `TJT12052018_L4`) at **4320×2416 12-bit RGGB Bayer** (`ISO 200` locked, `AgcIdx=64`). Both frames below are decoded directly from the camera's hardware V50 RAW-ABC bitstream with **identical locked white balance and display scaling**:

| Frame 5 — `1.95 ms` (`EXP=144`), ISO 200 | Frame 15 — `7.81 ms` (`EXP=112`), ISO 200 |
| :---: | :---: |
| ![Frame 5 at 2ms ISO 200](assets/samples/raw_2ms_iso200.jpg) | ![Frame 15 at 8ms ISO 200](assets/samples/raw_8ms_iso200.jpg) |
| Mean 12-bit: **`248.3 DN`** · Center Green: **`662.7 DN`** | Mean 12-bit: **`1043.8 DN` (`4.20×`)** · Center Green: **`2800.3 DN` (`4.23×`)** |

![Direct Manual Exposure Verification](assets/charts/exposure-linearity.svg)

---

## Unlocking the SD Card Slot Past AKASO's Hardcoded 100 MHz Cap

Benchmarking the exact same 64 GB UHS-I microSD card revealed **`77.3 MB/s`** on macOS vs **`39.2 MB/s`** inside the camera. Disassembling the V6 SD driver (`0x405a1d00..0x405a3700`) uncovered a 3-instruction software cap in AKASO's host callback (`0x40001488`) returning `0x6480` (`0x64 = 100 MHz`), forcing every SDR104 card down to **SDR50 (99.0 MHz)**.

Patching the callback to **`0xD0C0`** (`208 MHz` SDR104 + max `16 mA` CLK / `8 mA` CMD+DAT pad drive) unlocked `sd_mode = 6` (`SDR104`), but stock `sdCmd19Tune` (`0x4059DF40`) only scans **64 of the 256** delay-line states in `0x100040AD` (`Q0: clk_rvs=0, pos_latch=0`), causing every write above `145 MHz` to suffer TX skew and drop back to `99 MHz`.

Writing a custom **256-point 4-quadrant `CMD19` tuner** directly calling `0x405A4414` + restoring TRUE 1× clock via `0x4059ED40(sd, 7, -1, -1)` unlocked the hidden **`clk_rvs = 1` (`Q2`/`Q3`)** quadrants — locking **162.0, 180.75, AND full 198.00 MHz (`594/3`) SDR104** with **zero clock drops** and hitting **`61.66 MB/s` sustained over 32 MB (+57.2% over stock)**, exceeding even **1080p @ 30 fps 12-bit RAW-ABC (`58.3 MB/s`)** with zero hardware modification:

![AKASO V50 Pro SDIO Write Throughput Benchmark](assets/charts/sdio-write-benchmark.svg)

> Full register dumps, PLL tables, debugging stories (`L1 → LC`), and PCB hand-soldering notes are documented in **[docs/engineering-log.md](docs/engineering-log.md)** and **[docs/v6-firmware-analysis.md](docs/v6-firmware-analysis.md)**.

---

## Architecture Overview

- **Firmware Container (`SPHOST.BRN`):** Unencrypted, unsigned iCatch container. Integrity is checked by a 32-bit little-endian additive zero-sum checksum balanced by a single word at file offset `0x1FC` (`hal_flash_chksum.c` @ `0x4063c25c`).
- **Code Injection (`tools/build_lab_v2.py`):** Compiles standalone C ([firmware/src/lab_v2.c](firmware/src/lab_v2.c)) with `clang --target=armv7a-none-eabi -marm -mcpu=cortex-a7 -mfloat-abi=soft -mfpu=none -mno-unaligned-access -Oz`, links via a deterministic custom ELF32 ARM32 static linker into a verified zero-caller `.text` cave (`0x403C3900..0x403C52A0`, 6,560 bytes in unreachable UART `cmd_sd` shell handlers), stores runtime state in dead TestBench BSS (`0x40902A48..0x40902A90`), and gates the build with a Capstone disassembly check asserting **0 NEON/VFP instructions** (required because ThreadX worker threads like `thrSaveRaw` run without VFP context).
- **V50 RAW-ABC Format (`tools/decode_v50_raw.py`):** Hardware 6-bit Block Truncation Coding (BTC) on 16×4 Bayer macroblocks (4×15-byte sub-blocks for `G_left`, `G_right`, `R`, `B` = 60 bytes/block, 7.5 bits/pixel = `0.9375 B/px`, each 4-row stripe 16-byte aligned). Each 15-byte sub-block encodes 12-bit `min`, 12-bit `delta`, and 16×6-bit quantized residuals:
  $$\text{val} = \text{min} + \left\lfloor \frac{\lfloor (2 \cdot \text{delta} \cdot q) / 63 \rfloor + 1}{2} \right\rfloor$$

---

## Open CinemaRAW v7 (`TJT12052018_C7`) — Panasonic LUMIX Dark-Mode OS, Settings & Native RAW Playback

No `LABCAP.TXT` required — boots straight into a ground-up **Panasonic LUMIX (S5 II / GH6 / GH7) Dark-Mode OS** with **zero stock UI remnants**, custom 16-bit RGB565 palette & hardware alpha (`sp5kGfxAttrSet` @ `0x4044AFC8`), **verified `56.88 MB/s` sustained 198 MHz Q2 SDIO (`1.20 GB` continuous RAW)**, **dynamic 44-slot `1080P30` / 12-slot `4.3K 12b` DDR3 ring buffer**, **async 8 KB-stack on-camera 4.3K 16-bit Adobe `.DNG` photos**, **full-screen 4-Tab Settings with live `SD TEST` MB/s benchmark**, and **Native On-Camera RAW Video & Photo Playback**:

| Input | Action (Live Viewfinder) |
| :--- | :--- |
| **Tap `[SH AUTO]`** (bottom-left) | Toggles **Shutter Speed edit mode** (LUMIX Gold highlight, top hint `M:- OK:+`) — step `AUTO ↔ 1/30 .. 1/4000` live with **Front `MODE` (`-`)** & **Top `SHUTTER` (`+`)** |
| **Tap `[ISO AUTO]`** | Toggles **ISO edit mode** (Pro Cyan highlight) — step `AUTO ↔ 100 .. 3200` live with **Front `MODE` (`-`)** & **Top `SHUTTER` (`+`)** |
| **Tap `[▶ PB]`** | Opens **Native LUMIX Dark-Mode RAW Playback** — plays `.RVD` videos (`4.3K 12-bit RAW-ABC` & `2K 8-bit`, v2/v3) & views `16-bit .DNG` photos directly on the `320×240` LCD (`< PREV`, `PLAY/PAUSE`, `NEXT >`, 2-step safe `DEL`, `< EXIT`) |
| **Tap `[MENU]`** (bottom-right) | Opens full-screen **4-Tab LUMIX Dark-Mode Settings** (`REC` / `EXP` / `MON` / `SYS`) — Resolution (`4.3K 12b` .. `720p120`), Ring Buffer, 198 MHz Q2 Bus, Shutter, ISO, WB Lock, Framing Guides (`2.39:1 / 3x3 / Corners`), HUD Style, Gyro Log, Beep, 2-Step Safe Format SD, & live Q2 Re-Tune |
| **Front `MODE`** (or **Tap top-left Mode Badge**) | Cycles **`RAW VID`** (red) ↔ **`RAW PHO`** (cyan) ↔ **`H.265`** (gold) |
| **Top `SHUTTER`** (when not editing) | Starts/stops **`RAW VID`** (`D:\CIN_xxx.RVD` with live `MM:SS` tally), snaps **`RAW PHO`** (`D:\IMG_xxx.DNG`), or records **`H.265`** with locked manual exposure |

### Building & Exporting to ProRes 422 HQ / CinemaDNG

```bash
# Build Open CinemaRAW v6 SPHOST.BRN (0 NEON/VFP verified, 0x1FC zero-sum checksum)
.venv/bin/python3 tools/build_cinema_raw.py

# Convert a RAW Video (.RVD) to Full-Res 4.3K Apple ProRes 422 HQ (.mov) + gyro CSV (+ optional --dng)
.venv/bin/python3 tools/decode_rvd.py CIN_000.RVD --out-dir out_cin000
```

---

## Legacy Lab Harness (`LABCAP.TXT`)

The original scripted benchmark/lab harness ([firmware/src/lab_v2.c](firmware/src/lab_v2.c) / [tools/build_lab_v2.py](tools/build_lab_v2.py)) remains preserved in the repo for reproducible hardware tests:

```ini
FRAMES=20          # 1..999 frames (press Record again mid-take to stop cleanly)
AE=0               # 0 = Manual Exposure, 1 = Auto Exposure
EXP=144            # Shutter expIdx = 16*log2(1/T_sec): 80=1/32s, 112=1/128s, 144=1/512s
ISO=16             # ISO agcIdx = 16*log2(ISO/100): 0=100, 16=200, 32=400, 48=800, 64=1600
STEP_AT=10         # Frame index for mid-take exposure step (0 = off)
EXP2=112           # Target expIdx after STEP_AT
KEEP_MANUAL=0      # 0 = restore AE after take, 1 = stay locked
BENCH=0            # 1 = run SDIO clock/TX-invert benchmark -> D:\LAB_SD.BIN
```

---

## Repository Structure

| Path | Description |
| :--- | :--- |
| [firmware/src/cinema_raw.c](firmware/src/cinema_raw.c) | **Open CinemaRAW v1 (`TJT12052018_C1`)** — 198 MHz Q2 turbo, 60 MB async DDR3 RAW video ring buffer, 12-bit RAW photo, live Shutter/ISO controls, and redesigned Cinema HUD |
| [tools/build_cinema_raw.py](tools/build_cinema_raw.py) | Clang ARM32 compiler driver, custom ELF32 relocator, 4-hook patcher (`Key`/`Shutter`/`Frame`/`OSD`), Capstone 0-NEON gate, and `0x1FC` checksummer |
| [firmware/src/lab_v2.c](firmware/src/lab_v2.c) | Historical freestanding ARM32 lab/SDIO benchmark firmware (`L2–LJ`) |
| [tools/build_lab_v2.py](tools/build_lab_v2.py) | Build script for the lab/benchmark harness |
| [tools/decode_v50_raw.py](tools/decode_v50_raw.py) | Vectorized NumPy decoder for iCatch V50 RAW-ABC 12-bit Bayer compression |
| [tools/decode_rvd.py](tools/decode_rvd.py) | `.RVD` streaming RAW video parser, exposure/gyro telemetry CSV exporter, and preview renderer |
| [tools/arm_inspect.py](tools/arm_inspect.py) | Capstone ARM32 disassembler & string/xref helper for `offset3` (`0x40000000`) |
| [tools/sptool.py](tools/sptool.py) | iCatch `SPHOST.BRN` unpacker/carver |
| [docs/v6-firmware-analysis.md](docs/v6-firmware-analysis.md) | V6_181205 memory map, hook addresses, update verifier, and sensor/gyro driver symbols |
| [docs/engineering-log.md](docs/engineering-log.md) | Complete chronological lab notebook (`L1 → LC`), raw benchmarks, debugging war stories, and hardware PCB mod blueprint |

---

## Roadmap
- [x] Firmware extraction, zero-sum checksum reversal, and `V6` hardware compatibility verification
- [x] 12-bit linear Bayer RAW capture (`4320×2416`) & exact V50 RAW-ABC compression reversal (`L1`)
- [x] Continuous `.RVD` RAW video streaming with per-frame ms timestamps & live ICG-20660 gyro (`L3`)
- [x] Direct live manual Shutter & ISO control with verified 4× linear RAW step (`L4`)
- [x] Full `198.0 MHz` TRUE 1× SDR104 unlock via custom 4-quadrant `clk_rvs=1` tuner (`39.2 → 61.66 MB/s`, **+57.2%**, beats 1080p30 12-bit RAW!) (`L5–LC`)
- [ ] **1080p @ 24 fps 12-bit RAW-ABC** using built-in hardware-DMA async ring buffer + CinemaDNG (`.dng`) export
- [ ] On-camera Shutter/ISO live button controls & LCD HUD overlay
- [ ] Off-camera custom RAW ISP (demosaic + denoise) + gyro-driven video stabilization benchmark vs stock EIS

> **Disclaimer:** Flashing modified firmware carries brick risk. Stock recovery images are not redistributed in this repository.
