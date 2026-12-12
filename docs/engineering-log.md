# AKASO V50 Pro Reverse-Engineering & Open CinemaRAW Log (`L1 → LJ`, `C1 → CA`)

Detailed chronological engineering notebook capturing every discovery, firmware address, hardware register, bug post-mortem, and benchmark dataset for future writeups and video breakdowns.

---

## 1. Hardware Platform Profile
- **Camera:** AKASO V50 Pro (Hardware Revision `V6`, stock `TJT08302018_V6`; matched cleanly to official `TJT12052018_V6` image — note `V5` builds have incompatible touchscreen drivers).
- **SoC / OS:** iCatch **V50 / SPCA6500** ARMv7-A Cortex-A7 running **ThreadX Cortex-A7/GNU G5.7.5.2**, base virtual address `0x40000000` (`offset3` starts at `0x612120` in `SPHOST.BRN`).
- **Image Sensor:** Panasonic **MN34110** (14 MP CMOS; live-view RAW modes observed: `4320×2416` 12-bit RAW-ABC in 4K30, `2160×1216` 8-bit Bayer in 1080P60).
- **IMU / Gyroscope:** InvenSense **ICG-20660** (SPI/I2C bus `0x30`, direct burst read from reg `0x41` via `0x401DA104`, initialized via `0x401D9FA0`).
- **Display / Wi-Fi:** `ST7789` LCD, `RTL8189ES` SDIO Wi-Fi.
- **Free DDR3 RAM in Video Preview:** **≥ 192 MB** (verified by allocating `24 × 8 MB` contiguous blocks simultaneously via `osMemAlloc` @ `0x4066AB88`).
- **Parent PLL Clocks (Measured Live on Hardware):**
  - `PLL0` (`0x405F8E7C`): **`648.00 MHz`**
  - `PLL1` (`0x405F8EF0`): **`723.00 MHz`**
  - `PLL2` (`0x405F8F64`): **`594.00 MHz`**
- **Hardware HEVC/H.265 Encoder (`V50HevcEncoder`):** 8-bit Main Profile only (`HAL_HVC_ENC_YUV_NV16`, `HAL_HVC_ENC_YUV_420ABC`). No 10-bit Main 10 silicon support.

---

## 2. Firmware Iteration Log & Debugging War Stories

### Pre-Flash Validation: Stock Gyro (`EISCAL.TXT`)
- Discovered stock factory gyro dump trigger (`EISCAL.TXT` on SD root).
- Verified on unmodded camera: dumped `360,000`-byte `gyro.raw` (`15,000 × 24B` records: `int32 gx, gy, gz, rsv; uint32 seq, pad`).

### `TJT12052018_L1` — First Custom Firmware & 12-Bit RAW Capture
- Verified `SPHOST.BRN` has no cryptographic signature — only a 32-bit little-endian additive zero-sum checksum balanced at offset `0x1FC` (`hal_flash_chksum.c` @ `0x4063c25c`).
- Hooked Video Preview Shutter (`0x400325D0`) to invoke internal shell command `cmdPrvRaw` (`0x404013C8`) with `("2", "1", "2")`.
- **Result:** Flashed cleanly, displayed `TJT12052018_L1`, wrote `LAB_META.TXT` and two distinct `9,789,632`-byte `4320×2416` 12-bit Bayer RAW frames (`Sen0-00000.RAW`, `Sen0-00001.RAW`).
- **Codec Reversal:** Disassembled `read_rawabc` (`0x403c8af0`) to reverse-engineer iCatch's hardware **V50 RAW-ABC** 6-bit BTC compression (60 bytes per 16×4 RGGB macroblock, 16-byte aligned 4-row stripes) and wrote vectorized decoder [tools/decode_v50_raw.py](../tools/decode_v50_raw.py).

### `TJT12052018_L2` — First C Firmware Injection & The ThreadX NEON Freeze Post-Mortem
- Built custom freestanding C firmware ([firmware/src/lab_v2.c](../firmware/src/lab_v2.c)) + deterministic Python ELF32 ARM32 static linker ([tools/build_lab_v2.py](../tools/build_lab_v2.py)) targeting verified dead `.text` cave `0x40026200..0x40026C08` (2,568 bytes, 0 incoming `BL`s) and dead TestBench BSS `0x40902A48..0x40902A90` (72 bytes).
- **Bug:** Camera flashed and booted cleanly, then **froze immediately on pressing Record** (recoverable via battery pull).
- **Forensics:** Inspecting the SD card revealed two **0-byte** files (`LAB_000.RVD` and `LAB_001.RVD`). This proved `lab_on_shutter` ran 100% cleanly and `lab_on_raw_frame` opened the `.RVD` file on `thrSaveRaw` — then crashed **8 instructions later** at `0x4002689c`:
  ```arm
  0x4002689c: vld1.64 {d16, d17}, [r2]
  0x400268a4: vst1.8  {d16, d17}, [r2]!
  ```
  `clang -mcpu=cortex-a7` had auto-vectorized the 22-byte header string copy into NEON instructions. On ThreadX, `thrSaveRaw` is created without VFP/NEON context enabled, triggering an unhandled Undefined Instruction exception.
- **Fix:** Added `-mfloat-abi=soft -mfpu=none -mno-unaligned-access`, removed unnecessary `__attribute__((packed))` on naturally aligned structs, switched `FN_FS_OPEN` flag `4 → 0x24` (matching stock `fsSimpleWrite`), and added an automated Capstone build gate asserting **0 `v*` (NEON/VFP) instructions** in the cave.

### `TJT12052018_L3` — First Continuous RAW Video Stream (39.2 MB/s)
- Zero crashes. Streamed 4 complete 20-frame `.RVD` takes with monotonic ms timestamps and live 3-axis ICG-20660 gyro per frame:
  - **4K30 (`LAB_000.RVD`):** `4320×2416` 12-bit RAW-ABC (`9,789,632 B/frame`), **`4.20 fps`** (`238.2 ms` avg), **`39.2 MB/s`**.
  - **1080P60 (`LAB_002.RVD`):** `2160×1216` uncompressed 8-bit RGGB (`2,626,560 B/frame`), **`14.72 fps`** (`67.9 ms` avg), **`36.9 MB/s`**.
- **Bug Spotted:** `AE=0` locked exposure completely flat (`ExpIdx=112, AgcIdx=3`), but manual `EXP=144` / `STEP_AT=10` didn't change sensor registers.
- **Root Cause:** `0x401D6520` turned out to be `appStillCapExpAgcSet` (still photo capture only, writing pending fields `+0x1C/+0x1E`). The real live preview/video exposure setter is **`0x401D6660`** (`appPreviewExpAgcSet` → `sp5kPreviewExpAgcSet` @ `0x40442618` → `sensorExpAgcSet` @ `0x40566338`).

### `TJT12052018_L4` — Verified Direct Manual Shutter & ISO (4.20× Linear Step)
- Switched `FN_PV_EXP_AGC_SET` from `0x401D6520` → **`0x401D6660`**.
- Captured `LAB_000.RVD` (`4320×2416` 12-bit RAW, `AE=0`, `EXP=144` [1.95 ms] → `STEP_AT=10` → `EXP2=112` [7.81 ms], `ISO=16` [ISO 200]):
  - Frames `0–9`: `ExpIdx=144`, `AgcIdx=64`, `Mean12b = 248.3 DN` (`±0.08%`), `CenterG = 662.8 DN` (`±0.05%`).
  - Frame `10`: `flags=1` step commanded (`144 → 112`).
  - Frames `11–12`: `ExpIdx=112` registered; pixels still at `248.2 DN` (**exact 2-frame MN34110 rolling-shutter pipeline latency**).
  - Frames `13–19`: `Mean12b = 1043.8 DN` (`±0.05%`), `CenterG = 2800.9 DN` — **`4.20×` full-frame / `4.23×` center-green linear RAW jump** at fixed ISO 200!
  - Sustained rate: `4.12 fps` (`242.8 ms` avg, `38.4 MB/s`).

### `TJT12052018_L5` — On-Camera SDIO & DDR3 Hardware Diagnostic
- Benchmarked user's 64 GB ExFAT microSD card on macOS: **`77.3 MB/s`** (`64 MB` in `0.87 s`).
- Added `BENCH=1` mode writing `D:\LAB_SD.BIN`:
  - `halPllSdClkGet()` (`0x405F9A40`): **`99,000 KHz` (`99.00 MHz`)**
  - Active UHS mode (`sdCard0[0x70]` @ `0x40A5A548`): **`5` (`SDR50`)**
  - Supported speed mask (`sdCard0[0x6F]`): **`0x7F`** (all UHS-I modes including `SDR104`!)
  - 1.8V I/O rail switch (`0x10000119`): **`0x01`** (1.8V UHS-I already active!)
  - Pad control (`0x100003C0`): `0x00111011`
  - Free DDR3 RAM (`osMemAlloc` 8 MB blocks): **`192 MB`** (capped by our 24-block probe)
  - 32 MB sequential writes: **`39.22 MB/s`** (`4×8 MB`, `816 ms`), **`38.19 MB/s`** (`16×2 MB`, `838 ms`).

### `TJT12052018_L6` — Breaking AKASO's Hardcoded 100 MHz Cap (`0x40001488`)
- Traced `sp5kDiskCfgSet(3, 2, 0x40001488)` to AKASO's SD speed callback (`0x40001488`), which hardcoded **`0x64`** (`100 MHz`) at `0x40001518` (`0x6440`), `0x4000154C` (`0x6480`), and `0x40001554` (`0x6400`), forcing `sdSpeedModeCheck` (`0x405A2AD8`) to downgrade all SDR104 cards to SDR50.
- Patched all 3 instructions to **`0xD0C0`** (`208 MHz` SDR104 + max `3` pad drive `16 mA CLK / 8 mA CMD+DAT`).
- **Result:** Camera successfully negotiated **`sd_mode = 6` (`SDR104`)** (`40.66 MB/s`), but `reduceSdClk` (`0x4059ED74`) dropped `198 MHz → 99 MHz` in one jump on the first write error, skipping intermediate frequencies.

### `TJT12052018_L7` — 64-Point CMD19 Phase-Tuning Frequency Sweep
- Swept all 6 exact V50 PLL divider steps (`118.80`, `129.60`, `148.50`, `162.00`, `180.75`, `198.00 MHz`) with live 64-point CMD19 tuning (`0x4059DF40`).
- **Result:** **Every single frequency up to `198.00 MHz` PASSED CMD19 read tuning!** Writing 64 MB at `198.00 MHz` triggered a write CRC fallback to `99.00 MHz`.

### `TJT12052018_L8` & `TJT12052018_L9` — Real Write Sweeps & TX Clock-Phase Invert Breakthrough
- Discovered undocumented V50 **SD TX clock-phase invert HAL function** at **`0x4063FCE0`** (writes `0x40` to `0x100040AC`; stock boot state `0x100040AC = 0x00`, RX latch `0x100040AD = 0xA2`).
- Ran real **16 MB (`2×8 MB`) sequential writes** at every PLL step both with `TX_INV=0` (`L8`) and `TX_INV=1` (`L9`):

| PLL Step | Parent Divider | `L8` (`TX=0x00`) | `L9` (`TX=0x40`) | Gain | Status (`L9`) |
| :---: | :---: | :---: | :---: | :---: | :--- |
| Stock `99.00 MHz` | `594 / 6` | `39.22 MB/s` | — | baseline | Stock SDR50 cap |
| `118.80 MHz` | `594 / 5` | `46.11 MB/s` | **`46.78 MB/s`** | +19.3% | **LOCKED (0 CRC err)** |
| **`129.60 MHz`** | **`648 / 5`** | `41.03 MB/s` | **`49.54 MB/s`** | **+26.3%** | **PEAK · LOCKED (0 CRC err)** |
| `148.50 MHz` | `594 / 4` | `3.42 MB/s` | `3.60 MB/s` | — | PCB resonance notch → dropped to 99 MHz |
| `162.00 MHz` | `648 / 4` | `12.53 MB/s` | `33.97 MB/s` | +2.71× | LOCKED (minor TX retries) |
| `180.75 MHz` | `723 / 4` | `10.44 MB/s` | `38.10 MB/s` | +3.65× | LOCKED (minor TX retries) |
| `198.00 MHz` | `594 / 3` | `41.34 MB/s` | `39.51 MB/s` | — | LOCKED (minor TX retries) |

- **Significance:** **`49.54 MB/s`** sustained (`0 CRC errors`) at `129.60 MHz` + `TX_INV=1` exceeded the **`46.6 MB/s`** data rate of **1920×1080 @ 24 fps 12-bit RAW-ABC** (`1.94 MB/frame`).

### `TJT12052018_LA` — Deep SDIO Sweep (`144.60 MHz` Record: `51.28 MB/s`) & `0x100040AD` Bit Decode
- Expanded `.text` cave from `2,568 B` → **`6,560 B`** (`0x403C3900..0x403C52A0`, verified 0 external `B`/`BL` targets inside unreachable UART `cmd_sd` shell handlers).
- **New All-Time Record — Untested `144.60 MHz` (`PLL1 723 / 5`), 16 MB Sequential Writes:**
  - `TX_INV = 0` (`0x100040AC = 0x00`): `337 ms` → **`47.48 MB/s`** (`clk_after = 144.60 MHz`, **LOCKED, 0 CRC errors**)
  - **`TX_INV = 1` (`0x100040AC = 0x40`): `312 ms` → `51.28 MB/s` (`clk_after = 144.60 MHz`, LOCKED, 0 CRC errors — +30.8% over stock `39.22 MB/s`!)**
  - Sits cleanly `3.9 MHz` below the `148.5 MHz` PCB resonance notch, delivering **`70.9%`** of the `72.30 MB/s` raw 4-bit wire rate through ExFAT!
- **198.00 MHz (`594 / 3`) Drive × TX × 16-Tap Phase Sweep (24 Tests, 4 MB each):**
  - All 8 combinations of `drv ∈ {0, 1, 2, 3}` × `TX_INV ∈ {0, 1}` dropped immediately `198.0 → 99.0 MHz` on writes (`34.5–38.8 MB/s`, i.e., `99 MHz` speed).
  - All 16 single-axis `phase` taps (`0..15`, keeping `base_latch` from CMD19) also dropped `198.0 → 99.0 MHz` (`2.9–40.0 MB/s`).
- **Key Discovery from Disassembling `Qscan` (`0x401AF5E0`):**
  - Decoded the exact hardware bitfields of `0x100040AD` (`FN_SD_PHASE_SET`):
    - `bits[2:0]`: `clk_delay` (`0..7` taps), `bit[3]`: `clk_rvs` (signed `phase ∈ [-8, +7]` → **SD CLK output phase**)
    - `bits[7:5]`: `data_delay` (`0..7` taps), `bit[4]`: `pos_latch` (signed `latch ∈ [-8, +7]` → **RX data sample latch**)
  - **Why sweeping `phase` alone failed at `198 MHz`:** Shifting `clk_delay` (`bits[3:0]`) shifts the round-trip timing of the card's write CRC status token, invalidating the CMD19 `latch` (`bits[7:4]`) unless both are co-swept.

### `TJT12052018_LB` & `TJT12052018_LC` — Custom 256-Point 4-Quadrant `clk_rvs=1` Tuner: **FULL 198.0 MHz SDR104 LOCKED AT `61.66 MB/s` (+57.2%)!!**
- **Disassembling `sdCmd19Tune` (`0x4059DF40`):** Discovered iCatch's stock tuner ONLY scans `0..7 × 0..7` (`clk_rvs=0, pos_latch=0` — **25% of `0x100040AD`**), completely ignoring `clk_rvs=1` (`bit 3`) and `pos_latch=1` (`bit 4`).
- **`LB` (`LAB_SD11.BIN`) — ExFAT Overhead & Hidden `÷ 2` Divider Catch:**
  - Proved ExFAT cluster allocation overhead is **< 1%** (`30.98 MB/s` grow vs `30.68 MB/s` pre-allocated overwrite) and `16 MB` chunks beat `512 KB` chunks by `+10.3%`.
  - Caught a crucial SD controller quirk: when boot fallback (`reduceSdClk` @ `0x4059ED74`) trips, it sets **`sdCard0[0x71] = 4` (`÷ 2` clock divider in `0x10004080` via `0x4059ED40`)**. Calling `halPllSdClkSet` alone leaves the pin running at half clock (`72.3 / 81.0 / 90.4 / 99.0 MHz`, scaling linearly at `81–86%` wire efficiency!).
- **`LC` (`LAB_SD12.BIN`) — TRUE 1× (`sd[0x71] = 7` via `0x4059ED40`) + Full 4-Quadrant (`Q0..Q3`) Sweep:**
  - At `144.60 MHz` (`723/5`): `52.29 MB/s` (`drv=3`), **`54.42 MB/s` (`drv=1`, 8 mA CLK / 4 mA DAT — softer drive reduces SSN ground bounce!)**.
  - Across **`162.00`, `180.75`, and `198.00 MHz`**, **every single `Q0`/`Q1` (`clk_rvs=0`) test failed and dropped to `99 MHz`** — while enabling **`clk_rvs=1` (`Q2`/`Q3`)** locked **ALL THREE** at **TRUE 1× FULL CLOCK** with zero drops:

| Clock (TRUE 1×) | Stock `Q0` (`clk_rvs=0`) | Custom `Q2`/`Q3` (`clk_rvs=1`) | `0x100040AD` | Status |
| :---: | :---: | :---: | :---: | :--- |
| `144.60 MHz` (`723/5`) | `52.29 MB/s` (`drv=3`) | **`54.42 MB/s`** (`drv=1`) | `0x42` | TRUE-1× LOCKED |
| `162.00 MHz` (`648/4`) | dropped → `49.5 MHz` | **`51.28 MB/s`** (`Q3`) | `0x5A` | **TRUE-1× LOCKED** |
| `180.75 MHz` (`723/4`) | dropped → `99.0 MHz` | **`54.79 MB/s`** (`Q3`) / `54.05` (`Q2`) | `0x5A` / `0x4A` | **TRUE-1× LOCKED** |
| **`198.00 MHz` (`594/3`)** | dropped → `99.0 MHz` | **`61.66 MB/s` (32 MB grow)** / `57.35` (32 MB overwrite) | **`0xAA` (`Q2`)** | **TRUE-1× LOCKED (64 MB, 0 drops!!)** |

- **Significance:** **`61.66 MB/s` sustained (+57.2% over stock `39.22 MB/s`, zero soldering!)** surpasses both **1080p @ 24 fps (`46.6 MB/s`)** AND **1080p @ 30 fps (`58.3 MB/s`)** 12-bit RAW-ABC video!

### `TJT12052018_LD` — **`63.75 MB/s` (`+62.5%`!)**, Hardware DMA & Silicon Overclock Wall Mapped
- **New All-Time Genuine Hardware Record (`198.00 MHz` `Q2`, `0xAA`, `drv=3`, `tx=0`, `dma=2048`):**
  - Turning `TX_INV` back to `0` (`0x100040AC=0x00`) when `clk_rvs=1` (`Q2`) is active boosted `198 MHz` by **`+6.4 MB/s`**: **`63.75 MB/s`** (16 MB, `251 ms`) and **`63.49 MB/s`** (32 MB, `504 ms`, **+61.9% over stock `39.22 MB/s`**, `86.3%` of the card's 198 MHz scaled ceiling!).
  - Confirmed `drv=3` (`16 mA CLK / 8 mA DAT`) is mandatory at `198 MHz` (`drv=0..2` all fell back to `99 MHz`), and `Q2` has a clean **3-tap-wide locked write window (`0xA9, 0xAA, 0xAB`)** centered on `0xAA`.
  - Confirmed **`CMD23 = 1`** (`sdFlags = 0x87844502`) is already active.
- **Hard Silicon Limits Proved Directly on Hardware:**
  - **20-Bit Hardware SD DMA Ceiling (`0x10004190`):** Bumping `sdDmaMaxSectors` (`0x408F02A4`) from `2048` (`1 MB`) to `8192`/`16384` caused the hardware DMA counter to wrap at **`1,048,576 bytes` (`0xFFFFF` = 20 bits)** — independently caught by verifying `LAB_CHK.BIN` on macOS (`first_bad = 262,144` u32 words = exact `1 MB` mark!). Stock `2048` sectors (`1 MB`) is the exact hardware maximum.
  - **198 MHz PHY Wall (`216.0` & `241.0 MHz`):** Patching `0x405FA9E0` (`208000 → 250000 KHz`) unlocked `PLL0 648/3 = 216.0 MHz` and `PLL1 723/3 = 241.0 MHz`, both returning **`0/64` CMD19 passes** across all 4 quadrants.

### `TJT12052018_LE` — **`64.78 MB/s` Write / `89.64 MB/s` Read (`0` Bit Errors / `268M` Bits!)** & Dedicated `PLL2` Discovery
- **New All-Time Bit-Exact Hardware Records (`198.00 MHz`, `reg=0xC9`, `drv=3`, `tx=0`):**
  - **16 MB Peak:** `247 ms` → **`64.78 MB/s`** (+65.2% over stock `39.22 MB/s`!)
  - **32 MB Bit-Exact PRNG Write:** `498 ms` → **`64.26 MB/s`** (`198.00 MHz` 1× LOCKED)
  - **32 MB Bit-Exact PRNG Readback:** `357 ms` → **`89.64 MB/s`** (`90.5%` of 99 MB/s wire ceiling!)
  - **64 MB Continuous Sustained Write:** `1,011 ms` → **`63.30 MB/s`** (0 clock drops!)
  - **Dual Integrity Verification (On-Camera after RAM wipe + Independent Mac Verification):** **`0 / 8,388,608` bad u32 words (`0` errors across `268,435,456` bits!)**.
  - **All 13 `Q2` & `Q3` taps (`0x89..0xCB`, `0x99..0xBA`) stayed 100% locked at `198 MHz` (`57.4–64.8 MB/s`)** — huge phase margin!
  - **SD Pinout Identified via Asymmetric Drive:** Pin 5 is SD `CLK` (`high_pin=5` locked `198 MHz` at `61.78 MB/s`; `6..10` all dropped).
  - **Cache Clean Overhead:** `dcacheClean(32 MB)` (`0x4066D730`) takes just **`1 ms`** (already uses set/way clean-all).
- **Dedicated `PLL2` Discovery (`0x10000080..0x1000009F`):**
  - Live mux dump proved **`0x10000085` (SDIO) is the *ONLY* peripheral in the entire camera on `PLL2` (`val == 4`)!**
  - Live `PLL2` regs (`0x10000340..0x10000347`): `pre=0` (`27 MHz`), `mult=88` (`0x58`, VCO=`2,376 MHz`), `flag=0x0C` (`÷ 4` → `594.00 MHz`).
  - Stepping `mult = 88..95` via `halPll2Set(0, mult, 0, 0x0C)` (`0x405F95F8`) steps SD clock in **exact `2.25 MHz` increments** (`198.00 → 213.75 MHz`).

### `TJT12052018_LF` & `TJT12052018_LG` — Live `PLL2` Reprogram Limit & Complete Software Ceiling Map
- Testing `halPll2Set(0, 88, 0, 0x0C)` live during Video Preview (even after parking SDIO on `PLL0` at `129.6 MHz` and keeping stock `mult=88`) stalled the camera on the subsequent SD write — proving another live preview/DMA clock domain outside `0x10000080..0x1000009F` depends on `PLL2` not being turned off (`[0x10000343]=0`) mid-preview.
- **Final Proven Pure-Software SDIO Ceiling (All Hardware Knobs Exhausted):**
  - **Clock:** **`198.00 MHz` (`PLL2 594 / 3`)** (`216/241 MHz` = `0/64` CMD19 hard PHY wall; live `PLL2` disable unsafe in preview)
  - **Phase / Drive:** **`Q2` (`clk_rvs=1`, `0x100040AD = 0xC9` or `0xAA`), `drv=3` (`16 mA CLK / 8 mA DAT`), `TX=0`**
  - **DMA / Protocol / FS:** `sdDmaMaxSectors = 2048` (exact 20-bit HW register max `0x10004190`), `CMD23 = 1`, `dcacheClean(32 MB) = 1 ms`, ExFAT overhead `< 1%`
  - **Verified Bit-Exact Throughput:** **`64.78 MB/s` peak (16 MB)** · **`64.26 MB/s` (32 MB, `0 / 268M` bit errors)** · **`63.30 MB/s` (64 MB continuous)** · **`89.64 MB/s` readback** — **`+65.2%` over stock `39.22 MB/s`**, **`88%`** of the card's 198 MHz theoretical ceiling, with **zero soldering**, comfortably exceeding **1080p @ 30 fps 12-bit RAW-ABC (`58.3 MB/s`)**!

### `TJT12052018_LH` — Glitchless Live `PLL2` VCO Nudge (`200.25 → 211.50 MHz`!), `CMD6` 33–100 Ω, `CMD20`, `128 MB` Sustained
- **`CMD6` Full Capability Decode (`00 fa 80 01 80 01 80 0f 80 0f c0 01 80 1f 00 30`):** Card supports all 4 current limits (`200–800 mA`, already at **`800 mA`** max) and all 4 driver strengths (Type B `50 Ω`, Type A `33 Ω`, Type C `66 Ω`, Type D `100 Ω`). All 4 stayed 100% locked at `198 MHz` (`60.4–62.6 MB/s` over 32 MB).
- **`CMD20` (`0x405A3604`, V30 `START_RECORDING`):** Returned `0` (success); **128 MB continuous sustained write** at `198 MHz` hit **`62.50 MB/s`** (`2,048 ms`, **0 drops**, 0 thermal/SLC throttling!).
- **Glitchless Live `PLL2` VCO Nudge Breakthrough:** Bypassing `halPll2Set()` and writing **only `*(uint8_t*)0x10000342`** (`+1` at a time with 2 ms settle, never turning `PLL2` off) slewed `PLL2` smoothly from `594.00 → 634.50 MHz` (**`200.25 → 211.50 MHz`** SDIO clock) with **zero hangs** and **`35–36 / 64` CMD19 passes all the way to `211.50 MHz`**! Even accidentally paired with the weakest `100 Ω` (`g3=3`) card driver, **`200.25 MHz` (`63.49 MB/s`)** and **`209.25 MHz` (`44.94 MB/s`)** stayed TRUE-1× locked (and 32 MB PRNG check passed `0 / 8,388,608` bit errors on-camera & Mac!). Next (`LI`): re-run `200.25 → 213.75 MHz` with **`Type A 33 Ω` strongest card driver (`g3=1`)** + **write-phase tap sweep (`p ∈ {0,1,2,3}`)** at every step!

### `TJT12052018_C1` — Open CinemaRAW v1 (Async RAW Video + 12-Bit RAW Photo + Live Shutter/ISO + Redesigned Cinema HUD)
- **Standalone Cinema Firmware (`firmware/src/cinema_raw.c`, `tools/build_cinema_raw.py`, `6,100 / 6,560 B`, `0` NEON/VFP, `0x1FC = 0xd17dc9cc`):**
  - **Permanent 198.00 MHz `Q2` SDR104 Turbo:** Auto-tunes `Q2` (`clk_rvs=1, pos_latch=0`, `drv=3`, `tx=0`, `sd[0x71]=7`) via 64-point `CMD19` (`0x405A4414`), caches the optimal midpoint phase register, and keeps stock `208000 KHz` PLL ceiling intact (`64.26 MB/s` verified bit-exact).
  - **Async 60 MB DDR3 Ring Buffer + Dedicated Writer Thread (`thrCinWr`):** Allocates `6 × 10 MB` slots (`osMemAlloc` @ `0x4066AB88`, gracefully falling back `60 → 40 → 20 MB → sync`) large enough for full `4320×2416` 12-bit RAW-ABC frames (`9,789,632 B + 32 B` header). Producer `thrSaveRaw` (`prio 0x11`) `memcpy`s into DDR3 in ~12 ms and returns immediately while consumer `thrCinWr` (`prio 0x12`, `osThreadCreate` @ `0x4066DD2C`) streams continuously to SD in parallel, guarded by `in_frame` + drain delay before `osMemFree`.
  - **4 Clean Firmware Hooks:**
    - **Hook K (`0x4003251C`, `appVideoViewKeyHandler`):** Intercepts `UP` (`0xF1101030` — 11 Shutter speeds `AUTO`, `1/30..1/4000`), `DOWN` (`0xF1101034` — 7 ISO steps `AUTO`, `100..3200`), `MODE` (`0xF1001001` — cycles `RAW VID → RAW PHO → H.265 → Stock`), and early-stop `SHUTTER` ONLY when `*0x40904A88 == 0` (stock menus untouched!).
    - **Hook A (`0x400325D0`):** Triggers `RAW VID` (`CIN_xxx.RVD`), `RAW PHO` (`RVP_xxx.RVP`), or falls through to stock `H.265` (with manual Shutter/ISO + 198 MHz locked).
    - **Hook B (`0x40401D70`):** Captures 12-bit RAW-ABC frames + `sp5kOsTimeGet()` ms timestamp + live `expIdx`/`agcIdx` + ICG-20660 3-axis gyro.
    - **Hook C (`0x400358CC`, tail of `appVideoOsdShow`):** Renders the redesigned `320×240` Cinema HUD (color-coded `RAW VID` red / `RAW PHO` blue / `H.265` amber mode pill, live `REC 0042` / `SAVE 000` status, `198M` badge, subtle corner framing brackets, and highlighted bottom Shutter & ISO control pills) before calling `appOsd_GfxRefreshSet(1)` (`0x400159F4`) for flicker-free double-buffered display.
  - **Adobe DNG 1.4 / CinemaDNG Exporter (`tools/decode_rvd.py`):** Added pure-Python uncompressed 16-bit DNG 1.4 writer (`--dng` for `.RVD` sequences, automatic `.dng` for `.RVP` RAW photos) verified natively by macOS CoreImage (`com.adobe.raw-image`, `format: dng`, `4320×2416` 16-bit CFA).

### `TJT12052018_C2` — Clean Stop Fix, Native Custom Touchscreen Buttons (`0x40056C1C`), & 2-Button Up/Down Control
- **Root-Cause Fix for `C1` Stop Freeze (`0x4040159C`):** Real-hardware testing showed `C1` streamed real 12-bit RAW clusters (`fsck_exfat`: `/CIN_000.RVD is zero length but has clusters`), then froze on Stop because `cmdPrvRaw("0")` invokes `osThreadDestroy(thrSaveRaw)` (`0x4066DD70`), killing `thrSaveRaw` mid-frame while holding a hardware sensor buffer (`sp5kRawBufGet` without `sp5kRawBufRelease`) and leaving `in_frame=1` so `thrCinWr` never closed `fd`. **Fix:** Never call `cmdPrvRaw("0")`; instead set `*PTR_PVRAW_DONE = 1` (`0x4092D478`) & `*PTR_PVRAW_REQ_NUM = 0` (`0x4092D43C`), letting `thrSaveRaw`'s own exit path (`0x40401DCC..0x40401DF4`) cleanly call `sp5kPreviewRawDisable(0)` (`0x404F9F74`) and `sp5kRawBufRelease` (`0x404C27D0`).
- **Native Custom Touchscreen Registration (`appTpButtonDel` @ `0x40027C78`, `appTpButtonAdd` @ `0x40056C1C`):**
  - NOP'd `0x400358B8` (`bl 0x40041DB8`) to eliminate stock preview arrow icons & invisible legacy Wi-Fi/menu touchboxes.
  - Registered 5 pixel-exact touch buttons directly onto our Cinema HUD (`[MODE]`, `[SHUTTER]`, `[ISO]`, `[SET]` → `0xF1001037` Stock Settings, and center viewfinder exit).
  - Tapping `[SHUTTER]` or `[ISO]` highlights the pill solid amber/blue (`M:- OK:+` hint) so the camera's **2 physical buttons** step the selected parameter **DOWN (`MODE`)** and **UP (`SHUTTER`)** bidirectionally!
  - Replaced the frame-count REC readout with a real **`R MM:SS`** elapsed timer updated every 500 ms, and locked `MODE` cleanly to **`RAW VID ↔ RAW PHO ↔ H.265`** so it never gets trapped in stock Photo/Playback loops. (`6,528 / 6,560 B`, `0` NEON/VFP, `0x1FC = 0x5cba5bce`.)

### `TJT12052018_C3` — Direct On-Camera 4.3K Adobe `.DNG` Photos, 512B-Aligned 120 MB RAW Video (`+3.3×` DMA), & Full-Res ProRes 422 HQ
- **Real-Hardware `C2` Telemetry Breakthrough (`CIN_000.RVD`, `4320×2416` 12-bit RAW-ABC, `1/60 s`, `ISO 1600`, `198.0 MHz`):**
  - Frames `0..5` burst into the DDR3 ring at **`25.0 fps` (`30–49 ms/frame`, `233 MB/s`)**, proving the async DDR3 pipeline captures full `4.3K` 12-bit RAW at full sensor rate.
  - Sustained SD drain dropped to `19.5 MB/s` solely because `64 B`/`32 B` headers left every `fsFileWrite` unaligned (`offset % 512 != 0`), forcing slow sector bounce writes, while `thrCinWr` (`prio 0x12`) trailed `thrSaveRaw` (`prio 0x11`).
- **`TJT12052018_C3` Dual-Cave Architecture (`6,556 / 6,560 B` @ `0x403C3900` + `2,648 / 2,720 B` @ `0x403C2D00`, `0` NEON/VFP, `0x1FC = 0x2ecad6dd`):**
  - **512-Byte Sector-Aligned `.RVD` (`"V50LAB03"` / `"FRM3"`):** Both file and frame headers padded to exact `512` bytes (`512 + 9,789,632 = 19,121` exact sectors), restoring full **`64.26 MB/s`** multi-sector SD DMA (`+3.3×` sustained speed!).
  - **120 MB Async DDR3 Ring Buffer + `prio 0x10` Writer Thread:** Allocates up to `12 × 10 MB` slots (12-frame `25–30 fps` 4.3K burst!) and raises `thrCinWr` priority above `thrSaveRaw` (`0x10` > `0x11`) so SD DMA never starves.
  - **Direct On-Camera Adobe DNG 1.4 Photo Writer (`.text.dng` @ `0x403C2D00`):** `RAW PHO` now unpacks V50 RAW-ABC on the Cortex-A7 CPU (pure ARM32 integer, 0 NEON) and streams a standards-compliant 512B-aligned 16-bit **`D:\IMG_xxx.DNG`** directly to the SD card — verified **`0 / 10,437,120` pixel errors** vs Python decoder and natively recognized by macOS CoreImage (`com.adobe.raw-image`, `4320×2416` 16-bit).
  - **Full-Res `4320×2416` Apple ProRes 422 HQ `.mov` Pipeline:** Added vectorized full-res Bayer demosaicing (`tools/decode_rvd.py`), native macOS AVFoundation ProRes 422 HQ encoder (`tools/make_prores_mov.swift`), and double-clickable SD-card converter (`tools/Convert_RAW_to_Video.command`).

### `TJT12052018_C4` — True `Q2` Phase Register Fix (`(l<<5)|0x08|p`), Post-Write SDIO Verification & Tri-Cave Layout
- **Root-Cause Catch on `C1–C3` Sustained Rate (`19.5 MB/s` instead of `64.26 MB/s`):** Real-hardware `CIN_001.RVD` (`2160×1216` 1080p mode) burst 12 straight frames at exact **`30.0 fps` (`32–34 ms/frame`)** into the 120 MB DDR3 ring, then stalled `3.3 s` and drained at `19.5 MB/s` (`7.5 fps`). Auditing `cinema_raw.c` against `LE` (`lab_v2.c`) caught a 1-line bit-layout typo in `scan_q2_cmd19`: `0x80 | ph` instead of **`(l << 5) | 0x08 | p`** (`bits[7:5]=latch`, `bit[4]=pos_latch=0`, `bit[3]=clk_rvs=1`, `bits[2:0]=phase`), causing `C1–C3` to pick a bad `Q0` tap that triggered `reduceSdClk` retries (`198 → 99 → 49.5 MHz`) on the first write!
- **`TJT12052018_C4` Fix (Tri-Cave: `6,080/6,560 B` @ `0x403C3900`, `2,648/2,720 B` @ `0x403C2D00`, `700/1,288 B` @ `0x40026700`, `0` NEON/VFP, `0x1FC = 0x29689da9`):**
  - Replaced `scan_q2_cmd19()` with the exact proven 2D `(l, p)` centroid scanner on `(l << 5) | 0x08 | p` (matching `LE`'s `0xC9` / `0xAA` `64.26 MB/s` bit-exact record).
  - Updated `finalize_rvd_file()` to log the **actual post-write effective SD clock** (including `sd[0x71]` `÷ 2` detection) and `cinema_writer_thread()` to verify `FN_FS_WRITE(...) == total` on every frame.

### `TJT12052018_C5` — Full Panasonic LUMIX Dark-Mode OS & Complete Settings Redesign (Zero Stock UI)
- **Expanded Verified Code Cave (`0x403E5300..0x403EB940`, `26,176 B`):** Audited zero external branches/pointers in unreachable UART gamma test commands (`vflip`, `dwclip`, `ygamma`, `rgbgma`), giving `30 KB` total across 3 clean caves (`10,876/26,176 B` core + `2,648/2,720 B` `.text.dng` + `728/1,288 B` `.text.sdio`, `0` NEON/VFP, `0x1FC = 0x6d35aebc`).
- **True 16-Bit RGB565 Custom Palette & Hardware Alpha (`0..128`):** Bypassed the 24-color stock LUT by calling `sp5kGfxAttrSet` (`0x4044AFC8`) directly with custom RGB565 dark-mode colors (Matte Obsidian `0x0841`, Carbon Rail `0x10A3`, Card `0x18E4`, Highlight `0x2167`, Panasonic LUMIX Gold `0xF524`, Cinema Red `0xE165`, Pro Cyan `0x2DBE`, Green `0x2689`) and verified `0..128` hardware alpha (`0x406D961F`), paired with `FN_OSD_CLEAR` (`0x40016BA4`) and crisp `ENGLISH_22.SFN` (`0x407C9876`) so zero stock icons ever appear.
- **Full-Screen 4-Tab LUMIX Dark-Mode Settings UI (`REC` / `EXP` / `MON` / `SYS`):**
  - Real live hardware controls: **`appVideoSizeSet` (`0x40033E24`)** (`4.3K 12b / 2.7K / 1080p60 / 1080p30 / 720p120`), **Shutter (`AUTO, 1/30..1/4000`)**, **ISO (`AUTO, 100..3200`)**, **WB Lock (`sp5kAwbModeSet` `0x40443034`)**, **Framing Guides (`2.39:1 / 3x3 / Corners / Off`)**, **HUD Style (`PRO / CLEAN`)**, **Gyro Log**, **Beep (`0x4000CBA4`)**, **2-Step Safe Format SD (`0x4000AC9C` + `0x4000AD14`)**, **Live 198 MHz Q2 Re-Tune**, and **Graphical Live Battery Meter (`0x40893678`)**.
  - Hybrid Touch + 2-Button Navigation: Tap any left-rail tab, any setting card, or `< EXIT` directly — OR navigate hands-free with **Front `MODE` (next row / next tab)** and **Top `SHUTTER` (change / toggle / execute)**.

### `TJT12052018_C6` — Native Panasonic LUMIX Dark-Mode RAW Video & `.DNG` Playback Mode
- **Direct OSD Page 8 Framebuffer & Delete API Discovery:**
  - Verified `sp5kGfxPageCapabGet(8, cap)` (`0x4044AEA8`) returns the raw cached DDR3 16-bit RGB565 (`0x0180`) OSD framebuffer (`cap[0] = pbuf`, `cap[1] = 240`, `cap[2] = 320`, physically rotated 270° matching `0x40015574` and `0x40015E0C`: `fb[vx * 240 + (239 - vy)] = rgb565`, followed by `FN_DCACHE_CLEAN` @ `0x4066D730` before `FN_OSD_REFRESH(1)`).
  - Verified `sp5kFsFileDelete(path)` (`0x405C1F80`) directly from the stock firmware updater (`0x40013160` deleting `D:\SPHOST.BRN`) and `sp5kFsFileRead` (`0x405C2004`, open mode `0x10` `RDONLY`).
- **Zero-Extra-BSS Architecture (`18,988/26,176 B` Cave 1, `2,648/2,720 B` Cave 2, `728/1,288 B` Cave 3, `0` NEON/VFP, `0x1FC = 0x729416cd`):**
  - Reuses `st->ring_base` (always `0` while `ACT_IDLE`) to hold a heap-allocated `PbState` (~132 KB in DDR3 including the cached `320×174` RGB565 viewport and `20 KB` SD stripe buffer), freed cleanly on `< EXIT`.
  - **Subsampled Direct Bayer → RGB565 Decoder:** Decodes `4.3K 12-bit RAW-ABC` (`.RVD` v2 & v3), `2K 8-bit Bayer` (`.RVD`), and `4.3K 16-bit Adobe DNG` (`D:\IMG_xxx.DNG`) using direct single-quad sub-block extraction (zero full-frame unpack, zero division in inner loop, integer `kGamma256` sRGB LUT for linear 12-bit/16-bit formats and direct companded mapping for 8-bit RAW, locked per-clip 97th-percentile AE + gray-world/daylight WB blend, and non-zero RGB565 `0x0841` color-key guard).
  - **Async Video Playback & Hybrid Touch/2-Button UI:** Added 1-tap `▶ PB` button in the Viewfinder dock; background `thrCinWr` streams `.RVD` frames smoothly while touch (`< PREV`, `PLAY/PAUSE`, `NEXT >`, 2-step crimson `DEL?`, `< EXIT`, center tap) and physical buttons (`MODE` = next, `SHUTTER` = play/pause or exit) stay 100% responsive.
  - **Host Unit Test Verified:** Compiled the exact C decoder against real hardware captures `captures/cinema_c2/CIN_000.RVD` (4.3K 12-bit), `captures/cinema_c3/CIN_001.RVD` (2K 8-bit), and a `write_native_dng_photo`-generated 4.3K 16-bit `.DNG` — verified `0` transparent pixels, `0` rotation-blit errors, and accurate color/exposure across all 3 formats.

### `TJT12052018_C7` — Real-Hardware `C6` Telemetry (`56.88 MB/s` / 1.2 GB), `RAW PHO` Stack-Overflow Fix, Dynamic 44-Slot `1080P30` Ring & Recordable-Only Modes
- **Real-Hardware `C6` SD Throughput Verification:**
  - `CIN_002.RVD` (`1,203,199,488 B` = **`1.20 GB`**, `458` frames of `2160×1216` RAW over `20.17 s`): stayed locked at **`198.0 MHz`** the entire 20 s, sustaining **`56.88 MB/s` (`22.70 fps` avg, `30.0 fps` burst)** — **nearly 3× faster** than `C3`'s `19.5 MB/s`!
  - `CIN_000.RVD` (`1,008,385,344 B` = **`1.01 GB`**, `103` frames of `4320×2416` 12-bit RAW-ABC over `21.26 s`): sustained **`45.23 MB/s` (`4.84 fps` avg, `27 fps` burst)**.
- **Root-Cause Fix for `RAW PHO` Freeze (`IMG_000.DNG = 0 B`):**
  - Forensics on `cmdPrvRaw` (`0x40401428: mov r3, #0x800`) proved `thrSaveRaw` only has a **`2,048 B` stack**. Calling `cinema_on_raw_frame` (`~600 B` stack due to local `RvdFrameHeader512`) + `write_native_dng_photo` (`764 B` stack due to local `uint8_t hdr[512]`) + `FN_FS_WRITE` overflowed `thrSaveRaw`'s stack on the very first write!
  - **Fix:** Offloaded DNG encoding & SD writing (`ACT_PHO_SAVE`) to `thrCinWr` with an **`8,192 B` (`0x2000`) stack**; eliminated `hdr[512]` from `write_native_dng_photo` stack (`764 B → 252 B`); extracted sync-fallback header out of `cinema_on_raw_frame` (`~600 B → 44 B` stack on `thrSaveRaw`!).
- **Recordable-Only Resolutions + Dynamic Ring Slots + Persistent Save + Live `SD TEST`:**
  - Audited the MN34110 sensor table (`0x406F06C4..0x406F3464`) and removed duplicate/unrecordable options (`2.7K 30` = identical 4.3K RAW payload; `1080P60`/`720P120`/`720P60` = `158–315 MB/s` impossible on SDIO, with no real 720p sensor mode). Kept only **`4.3K 12b`** (`hw 0`, `4320×2416` 12-bit) and **`1080P30`** (`hw 3`, `2160×1216` 30 fps) with identical Menu & Viewfinder labels and persistent NAND save via `appUserSettingSave` (`0x40011CCC`).
  - Upgraded `1080P30` ring buffer to dynamic **`44 × 2.63 MB = 115.6 MB`** slots (~6 s / 170+ straight frames at locked `30.0 fps` with zero drops!).
  - Added built-in 16 MB live SD write benchmark (`SYS → SD TEST`) reporting real measured `MB/s` and auto-deleting `D:\_SDTEST.BIN`.

### `TJT12052018_C8` — SoC Real-Time `1080p @ 30 fps` RAW Crop, `4K UHD` RAW-ABC Crop & `100–120 Mbps` 4K30 8-Bit `H.265+`
- **SoC Real-Time Active-Area Crop (`-21%` Data, 0% Quality Loss, Exact 512B Sector Alignment):**
  - **`1080P30` RAW (`2160×1216 → 1920×1080`):** Strips the unused 12.5% EIS overscan border (`y_off=68`, `x_off=120`, both even preserving exact RGGB Bayer phase) directly during the DDR3 ring write. Cuts payload `2,626,560 → 2,073,600 B` (`4,050` exact sectors), expands the 120 MB ring to **`58` full frames**, and drops 30.0 fps bandwidth to **`59.33 MB/s`** (matching our `56.88–64.26 MB/s` 198 MHz Q2 SDIO bus for **~45+ s to continuous locked `30.0 fps` 1080p RAW**!). Verified `0 / 2,073,600` pixel errors.
  - **`4K 12b` RAW (`4320×2416 → 3840×2176`):** Macroblock-aligned RAW-ABC crop (`y_st=30`, `x_blk=15`, `544 × 14,400 = 7,833,600 B`, `15,300` exact sectors, zero decompression). Cuts 4K 12-bit RAW by **20%** (`9.79 → 7.83 MB/f`, `15` ring slots, **+25% continuous FPS** — note 12-bit RAW-ABC is already `7.5 bpp`, smaller than uncompressed 8-bit RAW's `8.0 bpp`!). Verified `0 / 8,355,840` pixel errors.
- **Unlocked `H.265+` / `H.264+` 8-Bit Cinema Bitrate (`0x40895754` & `0x40895766`):**
  - Stock AKASO capped 4K30 H.265 at just `30 Mbps` (`60 × 0.5 Mbps`) and 1080p30 at `8 Mbps`! Patched both bitrate tables to **`100 Mbps` (H.265) / `120 Mbps` (H.264)** for **true 4K @ 30.0 fps 8-bit SoC-processed video** (`12.5–15 MB/s`, zero drops, 3.3×–7.5× stock bitrate) and **`60 Mbps`** for 1080p30.

### `TJT12052018_C9` — Real-Hardware `C8` Telemetry (`29.98 fps` 0-Drop 1080p RAW), LUMIX `H.265+` Rec HUD, 999-Frame Playback & Res-Switch Fix
- **Real-Hardware `C8` Verification:**
  - `CIN_003.RVD` (`1920×1080` SoC-cropped 8-bit RAW, `591.1 MB`): **`285` straight frames, `0` dropped**, exact **`29.98 fps`** (`9.472 s`, `33 ms` median, max `47 ms`, locked `198.0 MHz`)!
  - `CIN_006.RVD` (`3840×2176` SoC-cropped 12-bit RAW-ABC, `501.4 MB`): **`64` frames, `7.05 fps` avg (`+46%` over `C6`), `52.70 MB/s` sustained**, locked `198.0 MHz`!
  - `IMG_004.DNG` & `IMG_005.DNG` (`20.87 MB` each): back-to-back **freeze-free** `4320×2416` 16-bit Adobe DNG 1.4 photos verified natively by macOS `sips`.
- **Root-Cause Fixes in `TJT12052018_C9`:**
  - **Hook D (`0x400358E0` → `cinema_on_h265_rec_osd`):** Replaces stock `appVideoRecOsdShow` during `H.265+` recording with our dark-mode LUMIX recording HUD (red `H.265+` badge, live `MM:SS` tally from `gVideoCB.recSec` @ `0x4089560C`, framing guides, active Shutter/ISO, `OK: STOP`).
  - **OSD Refresh Fix (`cinema_on_osd_draw` → always `FN_OSD_REFRESH(1u)`) + `set_video_res` Settle (`120 ms` + `apply_exposure`):** Fixed `appVideoPreview`'s `appVideoOsdShow(0, ...)` (`0x400321EC`) leaving the old screen frozen after `H.265+` recording stopped AND glitching the Settings UI during `4K 12b ↔ 1080P30` sensor mode switches.
  - **3-Digit Playback Counter (`001/999`):** Removed the 2-digit `99` cap in `pb_draw_header_and_scrubber` so long `1080P30` clips (`285+` frames) count cleanly all the way through.
  - **V50-Safe `H.265+` Bitrates (`60 Mbps` 4K30 H.265 / `75 Mbps` H.264, `36 Mbps` 1080P30):** Brought bitrates inside the V50 HEVC Level 5.1/5.2 hardware FIFO limit (`2×–4.5×` stock) to prevent `[h265] error -> Delete %s`.

### `TJT12052018_CA` — Edge-to-Edge Full-Screen Recording Preview & 5-Second Auto Screen-Off
- **Full-Screen Recording Preview (`RAW VID` & `H.265+`):** Pressing Record hides both top and bottom HUD bars so the live camera preview fills 100% of the `320×240` LCD, leaving only the user's framing guides and a compact floating `(6, 6, 86×22)` translucent `● MM:SS` tally pill (automatically restoring the full LUMIX Viewfinder HUD on stop).
- **Hardware 5-Second Auto Screen-Off (`sp5kDispAttrSet` @ `0x40446080` + `sp5kGpioWrite(3, 0x20, 0)` @ `0x405F1D88`):** Reversed the stock LCD power-save handler (`0x4000408C..0x400041C0`). 5 seconds after recording starts (`RAW VID` or `H.265+`), turns off the display engine (`IMG` + `OSD`) and LCD backlight GPIO to save battery, registers a full-screen touch zone so tapping anywhere (or pressing a button) immediately wakes the screen without interrupting recording, and auto-wakes when recording stops.

---

## 3. Built-In Firmware Findings for Next Phase (1080p24+ 12-Bit RAW)
- **Built-In Multi-Threaded Hardware-DMA Async Ring Buffer:** `cmdPrvRaw("1", ...)` (`0x40401F80`) invokes `saveRawInit` (`0x404FBEB0`), allocating up to **4 × 32 MB (`128 MB`)** contiguous DDR3 ring buffers (`0x2000000` each) and spawning dedicated DMA producer (`savePrvFrmSaveFrmTask_Sen0` using hardware DMA `0x40601448`) and SD writer (`savePrvFrmSaveFileTask_Sen0`) threads.
- **Sensor RAW Format Codes (`0x404FB170`):** `0x300` = 12-bit V50 RAW-ABC (`0.9375 B/px`), `0x301` = 8-bit Bayer (`1.0 B/px`), `0x302` = packed 10-bit (`1.25 B/px`), `0x303` = packed 12-bit (`1.5 B/px`), `0x304` = 16-bit (`2.0 B/px`).

---

## 4. Optional Hand-Soldered PCB Mod Blueprint (Pushing Past the 198 MHz / 64.78 MB/s Software Ceiling)
The pure-software 4-quadrant `Q2` tuner (`LC–LE`) already locks `198.00 MHz` SDR104 cleanly at `64.78 MB/s` (`0` bit errors / 268M bits) with zero soldering. For anyone attempting to push past the `198 MHz` PHY wall (`216+ MHz` / `70–75 MB/s`), `L8`/`L9`/`LD` showed TX signal-integrity limits and a `148.5 MHz` resonance notch that could be improved via:
1. **Local `VDD_SD` Bulk + HF Decoupling:** Solder **`10 µF` + `0.1 µF` X5R/X7R MLCC** directly across microSD **Pin 4 (`VDD`)** and **Pin 6 (`VSS`)** to eliminate 300–400 mA NAND write droop.
2. **Low-Capacitance ESD Protection:** Remove/bypass high-capacitance (`5–15 pF`) ESD TVS diodes on `CLK / CMD / DAT0–3` (or swap to `<0.5 pF` parts like `TPD4E05U06` / `PESD5V0U1UL`).
3. **Series Damping Resistors:** Replace oversized (`33–100 Ω`) EMI resistors on `DAT0–3`/`CMD` with **`0–10 Ω`** and on `CLK` with **`15–22 Ω`** to damp reflections at 150–198 MHz.
4. **Verification:** Re-run `TJT12052018_L9` (`BENCH=1`) immediately after soldering to measure the exact before/after jump across `148.5 / 162.0 / 180.8 / 198.0 MHz`.
