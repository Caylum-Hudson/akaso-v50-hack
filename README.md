# AKASO V50 Pro Open Firmware & 12-Bit RAW Video Lab

Reverse-engineering and custom ARM32 firmware injection for the **AKASO V50 Pro** action camera (**iCatch V50 / SPCA6500 SoC**, ThreadX Cortex-A7, **Panasonic MN34110** 14 MP CMOS sensor, **InvenSense ICG-20660** 3-axis gyroscope).

Stock firmware is locked to JPEG stills and 8-bit H.264/H.265 video with heavy ISP sharpening, auto-exposure, and opaque EIS. This project unlocks **direct 12-bit linear Bayer RAW video streaming**, **deterministic manual Shutter & ISO control**, **synchronized per-frame millisecond timestamps + 3-axis gyro telemetry**, and **UHS-I SDR104 SDIO bus speeds (`51.28 MB/s`, +30.8% over stock)**.

---

## Key Hardware Milestones (All Verified on Real Camera)

| Capability | Stock `TJT12052018_V6` | Custom Lab Firmware (`L1–LA`) |
| :--- | :--- | :--- |
| **Still / Video Capture** | 8-bit ISP JPEG / H.264 / H.265 only | **4320×2416 12-bit linear RGGB Bayer RAW video** (`9.79 MB/frame`) & **2160×1216 8-bit Bayer** (`14.7 fps`) |
| **Manual Exposure** | Auto Exposure only (EV bias) | **Direct live Shutter (`expIdx`) + ISO (`agcIdx`) register control** (`AE=0`, mid-take exposure stepping) |
| **Exposure Linearity** | Tone-mapped / non-linear | **Verified `4.20×` linear RAW signal step** (`1.95 ms → 7.81 ms` @ locked ISO 200, `±0.05%` frame stability) |
| **Gyro & Timestamps** | Closed internal EIS | **Synchronized `sp5kOsTimeGet()` ms timestamp + live 16-bit ICG-20660 `(gx, gy, gz)` in every frame header** |
| **SD Card Bus Speed** | Hardcoded **99.0 MHz SDR50** (`39.2 MB/s`) | **Unlocked SDR104 (`144.6 MHz` [723/5] + TX phase invert `0x100040AC=0x40`) → `51.28 MB/s`** (0 CRC errors, zero soldering) |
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

Patching the callback to **`0xD0C0`** (`208 MHz` SDR104 + max `16 mA` CLK / `8 mA` CMD+DAT pad drive) unlocked `sd_mode = 6` (`SDR104`) and passed 64-point CMD19 read phase tuning all the way to **`198.0 MHz`**. Real 16 MB write sweeps across all 7 integer PLL dividers (`118.8 → 198.0 MHz`) revealed a sharp PCB resonance notch at `148.5 MHz` — and landing directly below it on **`144.60 MHz` (`PLL1 723 / 5`)** with the V50's undocumented **SD TX clock-phase invert (`0x4063FCE0(1)` → `0x100040AC = 0x40`)** pushed zero-error sustained writes to **`51.28 MB/s` (+30.8% over stock)**, comfortably beating the **`46.6 MB/s`** threshold required for **unlimited 1920×1080 24 fps 12-bit RAW-ABC video** on stock hardware:

![AKASO V50 Pro SDIO Write Throughput Benchmark](assets/charts/sdio-write-benchmark.svg)

> Full register dumps, PLL tables, debugging stories (`L1 → LA`), and PCB hand-soldering signal-integrity notes are documented in **[docs/engineering-log.md](docs/engineering-log.md)** and **[docs/v6-firmware-analysis.md](docs/v6-firmware-analysis.md)**.

---

## Architecture Overview

- **Firmware Container (`SPHOST.BRN`):** Unencrypted, unsigned iCatch container. Integrity is checked by a 32-bit little-endian additive zero-sum checksum balanced by a single word at file offset `0x1FC` (`hal_flash_chksum.c` @ `0x4063c25c`).
- **Code Injection (`tools/build_lab_v2.py`):** Compiles standalone C ([firmware/src/lab_v2.c](firmware/src/lab_v2.c)) with `clang --target=armv7a-none-eabi -marm -mcpu=cortex-a7 -mfloat-abi=soft -mfpu=none -mno-unaligned-access -Oz`, links via a deterministic custom ELF32 ARM32 static linker into a verified zero-caller `.text` cave (`0x403C3900..0x403C52A0`, 6,560 bytes in unreachable UART `cmd_sd` shell handlers), stores runtime state in dead TestBench BSS (`0x40902A48..0x40902A90`), and gates the build with a Capstone disassembly check asserting **0 NEON/VFP instructions** (required because ThreadX worker threads like `thrSaveRaw` run without VFP context).
- **V50 RAW-ABC Format (`tools/decode_v50_raw.py`):** Hardware 6-bit Block Truncation Coding (BTC) on 16×4 Bayer macroblocks (4×15-byte sub-blocks for `G_left`, `G_right`, `R`, `B` = 60 bytes/block, 7.5 bits/pixel = `0.9375 B/px`, each 4-row stripe 16-byte aligned). Each 15-byte sub-block encodes 12-bit `min`, 12-bit `delta`, and 16×6-bit quantized residuals:
  $$\text{val} = \text{min} + \left\lfloor \frac{\lfloor (2 \cdot \text{delta} \cdot q) / 63 \rfloor + 1}{2} \right\rfloor$$

---

## Quick Start (`LABCAP.TXT`)

Place `LABCAP.TXT` in the microSD card root to trigger Lab RAW video on **Record (Shutter)**. Delete `LABCAP.TXT` to return to stock H.264/H.265 video recording.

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

### Building & Decoding

```bash
# Build patched SPHOST.BRN (requires stock V6_181205 SPHOST.BRN in firmware/extracted/)
.venv/bin/python tools/build_lab_v2.py

# Decode a captured .RVD RAW video stream into PNGs + telemetry.csv (+ MP4 if ffmpeg installed)
.venv/bin/python tools/decode_rvd.py captures/lab_v4/LAB_000.RVD --out-dir out_dir
```

---

## Repository Structure

| Path | Description |
| :--- | :--- |
| [firmware/src/lab_v2.c](firmware/src/lab_v2.c) | Freestanding ARM32 C firmware hooks (RAW video streamer, manual Shutter/ISO, gyro/timestamp headers, SD benchmark) |
| [tools/build_lab_v2.py](tools/build_lab_v2.py) | Clang ARM32 compiler driver, custom ELF32 relocator, Capstone ISA safety gate, SDR104 patcher, and `0x1FC` zero-sum checksummer |
| [tools/decode_v50_raw.py](tools/decode_v50_raw.py) | Vectorized NumPy decoder for iCatch V50 RAW-ABC 12-bit Bayer compression |
| [tools/decode_rvd.py](tools/decode_rvd.py) | `.RVD` streaming RAW video parser, exposure/gyro telemetry CSV exporter, and preview renderer |
| [tools/arm_inspect.py](tools/arm_inspect.py) | Capstone ARM32 disassembler & string/xref helper for `offset3` (`0x40000000`) |
| [tools/sptool.py](tools/sptool.py) | iCatch `SPHOST.BRN` unpacker/carver |
| [docs/v6-firmware-analysis.md](docs/v6-firmware-analysis.md) | V6_181205 memory map, hook addresses, update verifier, and sensor/gyro driver symbols |
| [docs/engineering-log.md](docs/engineering-log.md) | Complete chronological lab notebook (`L1 → LA`), raw benchmarks, debugging war stories, and hardware PCB mod blueprint |

---

## Roadmap
- [x] Firmware extraction, zero-sum checksum reversal, and `V6` hardware compatibility verification
- [x] 12-bit linear Bayer RAW capture (`4320×2416`) & exact V50 RAW-ABC compression reversal (`L1`)
- [x] Continuous `.RVD` RAW video streaming with per-frame ms timestamps & live ICG-20660 gyro (`L3`)
- [x] Direct live manual Shutter & ISO control with verified 4× linear RAW step (`L4`)
- [x] SDIO SDR104 unlock + TX clock-phase invert (`39.2 → 51.28 MB/s` @ `144.6 MHz`, +30.8%) & DDR3 probe (`≥ 192 MB`) (`L5–LA`)
- [ ] **1080p @ 24 fps 12-bit RAW-ABC** using built-in hardware-DMA async ring buffer + CinemaDNG (`.dng`) export
- [ ] On-camera Shutter/ISO live button controls & LCD HUD overlay
- [ ] Off-camera custom RAW ISP (demosaic + denoise) + gyro-driven video stabilization benchmark vs stock EIS

> **Disclaimer:** Flashing modified firmware carries brick risk. Stock recovery images are not redistributed in this repository.
