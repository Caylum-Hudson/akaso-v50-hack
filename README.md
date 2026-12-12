# AKASO V50 Pro — Open CinemaRAW

[![Hardware](https://img.shields.io/badge/Camera-AKASO%20V50%20Pro%20(V6)-ea580c?style=flat-square)](#hardware-compatibility)
[![SoC](https://img.shields.io/badge/SoC-iCatch%20V50%20%2F%20Cortex--A7-1f6feb?style=flat-square)](#under-the-hood)
[![Build](https://img.shields.io/badge/Build-Open%20CinemaRAW%20v10%20(CA)-2ea043?style=flat-square)](#quick-start-build-flash--convert)
[![Mod](https://img.shields.io/badge/Hardware%20Mod-Zero%20Soldering-8957e5?style=flat-square)](#unlocking-198-mhz-sdr104-sdio-652-zero-soldering)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue?style=flat-square)](LICENSE)

Reverse-engineered, open-source **ARM32 custom firmware & dark-mode camera OS** for the **AKASO V50 Pro** action camera (**iCatch V50 / SPCA6500 SoC**, ThreadX Cortex-A7, **Panasonic MN34110** 14 MP CMOS sensor, **InvenSense ICG-20660** 3-axis gyroscope).

Stock firmware locks the camera to heavily sharpened 8-bit JPEG stills, auto-exposure-only 30 Mbps H.265 video, and a software-throttled 99 MHz SD card slot. **Open CinemaRAW v10 (`TJT12052018_CA`)** injects **24 KB of freestanding C** into three verified zero-caller code caves to turn a budget action camera into a manual RAW cinema tool — with **zero soldering**.

---

## Stock vs. Open CinemaRAW v10 (All Verified on Real Hardware)

| Capability | Stock `TJT12052018_V6` | Open CinemaRAW v10 (`TJT12052018_CA`) |
| :--- | :--- | :--- |
| **1080p RAW Video** | None | **`1920×1080` @ `29.98 fps` locked (`0` dropped frames)**, SoC-cropped Bayer RAW, 58-slot 120 MB DDR3 ring |
| **4K 12-Bit RAW Video** | None | **`3840×2176` 12-bit linear RGGB Bayer (RAW-ABC)** — `7.05 fps` sustained (`52.7 MB/s`), `25–30 fps` DDR3 burst |
| **RAW Still Photos** | 8-bit ISP JPEG only | **Direct on-camera `4320×2416` 16-bit Adobe `.DNG` 1.4** (`D:\IMG_xxx.DNG`, `0` pixel errors, opens in Lightroom/Resolve) |
| **H.265 / H.264 Video** | 30 Mbps 4K30 / 8 Mbps 1080p30 | **`H.265+` 60 Mbps 4K30 (`2×`) / 36 Mbps 1080p30 (`4.5×`)** & **`H.264+` 75 Mbps 4K30** with locked manual exposure |
| **Exposure Control** | Auto exposure only (EV bias) | **Live manual Shutter (`1/30`–`1/4000`) & ISO (`100`–`3200`) + WB Lock**, verified `4.20×` linear RAW step (`±0.05%`) |
| **Gyro & Timestamps** | Closed internal EIS | **Per-frame `ms` timestamp + live 16-bit ICG-20660 `(gx, gy, gz)`** in every `.RVD` frame header (`telemetry.csv`) |
| **SD Card Bus Speed** | Hardcoded **99.0 MHz SDR50** (`39.2 MB/s`) | **Bit-exact `198.0 MHz` TRUE 1× SDR104 (`Q2`, `clk_rvs=1`) → `64.78 MB/s` peak / `64.26 MB/s` write / `89.64 MB/s` read** (`0` bit errors / 268M bits, **+65.2%**) |
| **Camera OS & Playback** | Stock menus & icons | **Ground-up Panasonic LUMIX-inspired dark-mode OS** (16-bit RGB565 + hardware alpha, 4-tab Settings, native `.RVD`/`.DNG` playback, 5s LCD auto-sleep) |

---

## Verified 12-Bit Linear Bayer RAW & Manual Exposure

Captured in a single continuous take (`LAB_000.RVD`) at **4320×2416 12-bit RGGB Bayer** (`ISO 200` locked, `AgcIdx=64`). Both frames below were decoded directly from the camera's hardware V50 RAW-ABC bitstream with **identical locked white balance and display scaling**:

| Frame 5 — `1.95 ms` (`EXP=144`), ISO 200 | Frame 15 — `7.81 ms` (`EXP=112`), ISO 200 |
| :---: | :---: |
| ![Frame 5 at 2ms ISO 200](assets/samples/raw_2ms_iso200.jpg) | ![Frame 15 at 8ms ISO 200](assets/samples/raw_8ms_iso200.jpg) |
| Mean 12-bit: **`248.3 DN`** · Center Green: **`662.7 DN`** | Mean 12-bit: **`1043.8 DN` (`4.20×`)** · Center Green: **`2800.3 DN` (`4.23×`)** |

![Direct Manual Exposure Verification](assets/charts/exposure-linearity.svg)

---

## Unlocking 198 MHz SDR104 SDIO (+65.2%, Zero Soldering)

Benchmarking the exact same 64 GB UHS-I microSD card showed **`77.3 MB/s`** on macOS vs **`39.2 MB/s`** inside the camera. Disassembling the V6 SD driver (`0x405a1d00..0x405a3700`) uncovered two stacked software bottlenecks:

1. **AKASO's 100 MHz software cap (`0x40001488`):** Three instructions returned `0x6480` (`0x64 = 100 MHz`), forcing every SDR104 card down to **SDR50 (99.0 MHz)**. Patching them to **`0xD0C0`** (`208 MHz` SDR104 + max `16 mA` CLK / `8 mA` DAT pad drive) enabled `sd_mode = 6` (`SDR104`).
2. **Stock `sdCmd19Tune` (`0x4059DF40`) only scans 25% of the delay line:** Register `0x100040AD` encodes `((latch << 5) | (pos_latch << 4) | (clk_rvs << 3) | phase)`. Stock firmware only scans `Q0` (`clk_rvs=0, pos_latch=0`), causing writes above 145 MHz to suffer TX skew and silently drop back to 99 MHz.

Writing a custom **2D `(latch, phase)` centroid `CMD19` tuner** targeting the hidden **`Q2` (`clk_rvs=1`)** quadrant (`(l << 5) | 0x08 | p`) + restoring TRUE 1× clock via `0x4059ED40(sd, 7, -1, -1)` locked **198.00 MHz (`PLL2 594/3`)** with **zero clock drops** and **0 bit errors across 268,435,456 bits**:
- **16 MB Peak:** `64.78 MB/s` (**+65.2%** over stock)
- **32 MB Bit-Exact PRNG Write / Read:** `64.26 MB/s` write · `89.64 MB/s` readback (`0 / 8,388,608` bad u32 words)
- **64 MB / 128 MB Continuous Sustained:** `63.30 MB/s` / `62.50 MB/s`
- **Live RAW Video Capture:** `56.88 MB/s` sustained over `1.20 GB`, enabling locked **`29.98 fps` `1920×1080` RAW** (`0` dropped frames across 285 consecutive frames)

![AKASO V50 Pro SDIO Write Throughput Benchmark](assets/charts/sdio-write-benchmark.svg)

---

## On-Camera LUMIX Dark-Mode OS & Controls

Open CinemaRAW boots straight into a custom **Panasonic LUMIX (S5 II / GH6 / GH7)-inspired dark-mode interface** rendered directly in 16-bit RGB565 with hardware alpha (`sp5kGfxAttrSet` @ `0x4044AFC8`) — zero stock UI remnants and no config file required.

### Live Viewfinder & Recording

| Input | Action |
| :--- | :--- |
| **Front `MODE`** or **Tap Mode Badge** | Cycles **`RAW VID`** (red) ↔ **`RAW PHO`** (cyan) ↔ **`H.265+`** (gold) |
| **Top `SHUTTER`** (idle) | Starts/stops **`RAW VID`** (`D:\CIN_xxx.RVD`), snaps 16-bit **`RAW PHO`** (`D:\IMG_xxx.DNG`), or records **`H.265+`** |
| **Tap `[SH AUTO]`** | Toggles Shutter edit mode (gold highlight) — step `AUTO`, `1/30`–`1/4000` using **Front `MODE` (`-`)** & **Top `SHUTTER` (`+`)** |
| **Tap `[ISO AUTO]`** | Toggles ISO edit mode (cyan highlight) — step `AUTO`, `100`–`3200` using **Front `MODE` (`-`)** & **Top `SHUTTER` (`+`)** |
| **Tap `[▶ PB]`** | Opens **Native On-Camera RAW Playback** (`.RVD` videos up to 999 frames & `.DNG` stills directly on the 320×240 LCD, with async play/pause and 2-step safe `DEL`) |
| **Tap `[MENU]`** | Opens full-screen **4-Tab Settings** (`REC` / `EXP` / `MON` / `SYS`) — touch or hands-free 2-button navigation |
| **During Recording** | HUD hides for **edge-to-edge full-screen preview** + floating `● MM:SS` tally; LCD & backlight auto-sleep after **5 seconds** (tap anywhere to wake without stopping recording) |

### 4-Tab Settings Menu (`REC` / `EXP` / `MON` / `SYS`)
- **`REC // CAPTURE`:** Capture Mode (`RAW VID` / `RAW PHO` / `H.265+`), Resolution (`4K 12b` / `1080P30`, saved persistently to NAND), Ring Buffer (`120 MB` / `60 MB`), SDIO Bus (`198M Q2` / `99M STD`)
- **`EXP // EXPOSURE`:** Shutter (`AUTO`, `1/30`–`1/4000`), ISO (`AUTO`, `100`–`3200`), White Balance (`AUTO` / `LOCKED`), Reset All
- **`MON // DISPLAY`:** Framing Guides (`2.39:1` / `3x3 GRID` / `CORNERS` / `OFF`), HUD (`PRO` / `CLEAN`), Gyro Telemetry (`ON` / `OFF`), Beep (`ON` / `MUTE`)
- **`SYS // SYSTEM`:** 2-Step Safe Format SD, Built-in 16 MB `SD TEST` (reports real measured MB/s), Clip Counter (`#xxx`), Exit

---

## Quick Start: Build, Flash & Convert

### Hardware Compatibility
- **Supported:** **AKASO V50 Pro — Hardware Revision `V6`** (stock firmware `TJT08302018_V6` or `TJT12052018_V6`).
- **Not supported:** `V4`/`V5` hardware revisions (different touchscreen drivers — do **not** flash a `V6` image onto a `V5` camera).
- **Stock firmware not included:** Copyrighted AKASO `SPHOST.BRN` blobs are not redistributed here. You must supply your own official `TJT12052018_V6` `SPHOST.BRN`.

### 1. Install Dependencies
Requires **Clang** (with ARMv7 target support, e.g., macOS Xcode CLT or LLVM) and **Python 3.9+**:

```bash
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt

# Optional (macOS): compile hardware-accelerated Apple ProRes 422 HQ encoder
swiftc -O tools/make_prores_mov.swift -o tools/make_prores_mov
```

### 2. Build `SPHOST.BRN` (Open CinemaRAW v10)

```bash
.venv/bin/python3 tools/build_cinema_raw.py --stock-brn /path/to/TJT12052018_V6/SPHOST.BRN
```

The build script compiles `firmware/src/cinema_raw.c` with `clang --target=armv7a-none-eabi -marm -mcpu=cortex-a7 -mfloat-abi=soft -mfpu=none -mno-unaligned-access -Oz`, links it across all three verified code caves, verifies **0 NEON/VFP instructions** with Capstone, and updates the `0x1FC` zero-sum checksum to output `firmware/builds/V6_CINEMA_10/SPHOST.BRN`.

### 3. Flash to Camera
1. Format a microSD card (FAT32 / ExFAT) and copy the built `SPHOST.BRN` to the root (`D:\SPHOST.BRN`).
2. Ensure the battery is charged (>50%). Insert the SD card and power on the camera.
3. The camera automatically flashes and powers off (deleting `SPHOST.BRN` unless an empty `MP.MRK` file is present).
4. **To revert to stock:** simply copy your original `TJT12052018_V6` `SPHOST.BRN` to the SD card root and power on.

### 4. Convert `.RVD` RAW Video to ProRes 422 HQ / CinemaDNG

```bash
# Decode .RVD -> Full-Res Apple ProRes 422 HQ (.mov) + telemetry.csv
.venv/bin/python3 tools/decode_rvd.py /Volumes/SD/CIN_000.RVD --out-dir out_cin000

# Also export a 16-bit uncompressed Adobe CinemaDNG (.dng) sequence for DaVinci Resolve
.venv/bin/python3 tools/decode_rvd.py /Volumes/SD/CIN_000.RVD --out-dir out_cin000 --dng

# Batch-convert an entire SD card on macOS
./tools/Convert_RAW_to_Video.command /Volumes/SD
```

> **Note:** `RAW PHO` captures (`D:\IMG_xxx.DNG`) are already standards-compliant 16-bit uncompressed Adobe DNG 1.4 files straight off the SD card — no conversion step needed.

---

## Under the Hood

- **Firmware Container (`SPHOST.BRN`):** Unencrypted, unsigned iCatch container. Integrity is checked by a 32-bit little-endian additive zero-sum checksum balanced by a single word at offset `0x1FC` (`hal_flash_chksum.c` @ `0x4063c25c`).
- **Tri-Cave Injection & 0-NEON Safety Gate (`tools/build_cinema_raw.py`):** Custom deterministic ELF32 ARM32 static linker packs 24.3 KB of freestanding C into three zero-caller dead UART/test caves (`0x403E5300` [26 KB core/UI/PB], `0x403C2D00` [2.7 KB `.text.dng`], `0x40026700` [1.3 KB `.text.sdio`]) plus 72 B of dead TestBench BSS (`0x40902A48`). Because ThreadX worker threads like `thrSaveRaw` run without VFP/NEON context (and only have a 2 KB stack), the build gates on Capstone asserting **0 `v*` instructions** across all executable sections.
- **512-Byte Sector-Aligned `.RVD` (`V50LAB03`) + Async DDR3 Ring:** Both file and frame headers are padded to exact 512 bytes so every `sp5kFsFileWrite` hits multi-sector DMA alignment. `thrSaveRaw` copies/crops sensor frames into a 120 MB DDR3 ring buffer (`58` slots in 1080p / `15` slots in 4K) while a dedicated high-priority (`0x10`) writer thread streams to SD in parallel.
- **V50 RAW-ABC Format (`tools/decode_v50_raw.py`):** Reversed from `read_rawabc` (`0x403c8af0`). Hardware 6-bit Block Truncation Coding (BTC) on 16×4 Bayer macroblocks (4×15-byte sub-blocks for `G_left`, `G_right`, `R`, `B` = 60 B/block = 7.5 bpp, 16-byte aligned per 4-row stripe). Each sub-block stores 12-bit `min`, 12-bit `delta`, and 16×6-bit quantized residuals:
  $$\text{val} = \text{min} + \left\lfloor \frac{\lfloor (2 \cdot \text{delta} \cdot q) / 63 \rfloor + 1}{2} \right\rfloor$$

> Full register maps, PLL tables, every iteration from `L1 → LJ` and `C1 → CA`, bug post-mortems (including the ThreadX NEON crash and 2 KB stack overflow), and hardware PCB mod notes live in **[docs/engineering-log.md](docs/engineering-log.md)** and **[docs/v6-firmware-analysis.md](docs/v6-firmware-analysis.md)**.

---

## Repository Structure

| Path | Description |
| :--- | :--- |
| [firmware/src/cinema_raw.c](firmware/src/cinema_raw.c) | **Open CinemaRAW v10 (`TJT12052018_CA`)** — freestanding ARM32 C firmware (LUMIX dark-mode OS, 4-tab Settings, native RAW/DNG playback, 198 MHz Q2 tuner, 120 MB async ring, SoC crop, on-camera DNG writer, 5s LCD auto-sleep) |
| [tools/build_cinema_raw.py](tools/build_cinema_raw.py) | Clang ARM32 compiler driver, tri-cave ELF32 static linker, 8-site binary patcher, Capstone 0-NEON gate, and `0x1FC` checksummer |
| [tools/decode_rvd.py](tools/decode_rvd.py) | `.RVD`/`.RVP` RAW decoder, vectorized full-res Bayer demosaicer, CinemaDNG 1.4 exporter, ProRes 422 HQ driver, and gyro/exposure `telemetry.csv` exporter |
| [tools/decode_v50_raw.py](tools/decode_v50_raw.py) | Vectorized NumPy decoder for iCatch V50 RAW-ABC 12-bit Bayer compression |
| [tools/make_prores_mov.swift](tools/make_prores_mov.swift) | Zero-dependency macOS AVFoundation hardware Apple ProRes 422 HQ `.mov` encoder |
| [tools/Convert_RAW_to_Video.command](tools/Convert_RAW_to_Video.command) | Portable macOS batch converter for `.RVD` clips → `.mov` |
| [tools/arm_inspect.py](tools/arm_inspect.py) | Capstone ARM32 disassembler & string/xref helper for `offset3` (`0x40000000`) |
| [tools/sptool.py](tools/sptool.py) & [tools/parse.py](tools/parse.py) | SunPlus / iCatch `SPHOST.BRN` carver and `.SST`/`.SFN` Snappy resource helpers |
| [firmware/src/lab_v2.c](firmware/src/lab_v2.c) & [tools/build_lab_v2.py](tools/build_lab_v2.py) | Preserved `LABCAP.TXT` scripted hardware/SDIO benchmark harness (`L2–LJ`) |
| [docs/engineering-log.md](docs/engineering-log.md) | Complete chronological lab notebook (`L1 → LJ`, `C1 → CA`), benchmarks, and debugging war stories |
| [docs/v6-firmware-analysis.md](docs/v6-firmware-analysis.md) | V6_181205 memory map, hook addresses, updater checksum, and sensor/gyro driver symbols |

---

## Hardware Limits & Roadmap

### Proven Hardware Limits
- **198 MHz PHY Wall:** `216 MHz` (`PLL0 648/3`) and `241 MHz` (`PLL1 723/3`) return `0/64` CMD19 passes across all 4 quadrants without PCB signal-integrity modifications.
- **20-Bit SD DMA Counter (`0x10004190`):** Hardware DMA wraps at exactly `1,048,576 B` (`2048` sectors).
- **8-Bit HEVC Silicon:** `V50HevcEncoder` supports 8-bit Main Profile only (no 10-bit hardware silicon).

### Future Work
- [x] Firmware unpacking, `0x1FC` zero-sum checksum reversal, and `V6` compatibility mapping
- [x] Exact V50 RAW-ABC 12-bit Bayer compression reversal (`L1`) & live manual Shutter/ISO (`L4`)
- [x] Custom 4-quadrant `clk_rvs=1` SDIO tuner unlocking bit-exact `198 MHz` / `64.78 MB/s` (`L5–LE`)
- [x] Locked `29.98 fps` `1080p` RAW video, `4K` 12-bit RAW-ABC crop, on-camera 16-bit `.DNG` stills & `H.265+` (`C1–C8`)
- [x] Ground-up LUMIX dark-mode OS, 4-tab Settings, native RAW/DNG playback, full-screen rec & 5s LCD auto-sleep (`C5–CA`)
- [ ] **Gyroflow Integration:** Export `.gcsv` from `.RVD` ICG-20660 gyro telemetry for post-production optical stabilization
- [ ] **1080p 12-Bit RAW-ABC Sensor Mode:** Investigate MN34110 register tables for native 12-bit binned readout at 24–30 fps
- [ ] **Color Matrix Calibration:** Measure MN34110 ColorChecker Macbeth chart to replace approximate DNG `ColorMatrix1`

---

> **Disclaimer:** Flashing modified firmware carries brick risk. Test at your own risk, verify your camera is hardware revision `V6`, and keep a copy of your stock `SPHOST.BRN` for recovery. Released under the [MIT License](LICENSE).
