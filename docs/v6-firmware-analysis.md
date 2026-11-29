# AKASO V50 Pro V6 Firmware Analysis (`TJT12052018_V6`)

Static disassembly and control-flow analysis of `AKASO_V50 Pro_20181205_V6` (`TJT12052018_V6`, compiled Dec 4, 2018), carved from `firmware/downloads/AKASO_V50 Pro_20181205_V6.rar`.

## 1. Binary Layout & Hardware Profile

| Component | Offset in `SPHOST.BRN` | Size | Load VA | Notes |
|---|---|---|---|---|
| `SPHOST.header` | `0x000000` | `0x200` (512 B) | — | Magic `"SUNP BURN FILE"`, checksum word at `0x1FC` (`0xe949d129`) |
| `offset0` | `0x000200` | 593,408 B | `0x40040000` | Bootloader (`spca6500isp.bin`), identical across V4/V5/V6 |
| `offset1` | `0x091000` | 4,096 B | — | Board/config table, identical across V5 (`0829`, `1116`) & V6 (`1205`) |
| `offset2.A` | `0x092120` | 5,242,880 B | `A:\` (FAT16) | 287 files: UI resources (`.SST`/`.SFN` Snappy-compressed), `RO_RES/IQ/*`, `RO_RES/CALIB/CALIB.BIN` |
| `offset2.B` | `0x592120` | 524,288 B | `B:\` (FAT12) | 8 files: Wi-Fi & config files, identical across V5 & V6 |
| `offset3` | `0x612120` | 9,409,024 B | **`0x40000000`** | Uncompressed **ARM32** main RTOS firmware (iCatch V50 / SPCA6500) |
| `offset5` | `0xf0b320` | 592 B | — | Pixel calibration data, identical across V4/V5/V6 |
| `offset6` | `0xf0b570` | 5,000 B | `0x47ff0000` | `drampara-ddr.prm`, identical across V4/V5/V6 |

Confirmed hardware drivers compiled into V6:
- **Image Sensor:** Panasonic `MN34110` (`$unp_afe_panamn34110-50.00.02`, `$unp_tg_panamn34110-50.00.0D`)
- **6-Axis IMU / Gyro:** InvenSense `ICG-20660` (`GyroICG20660InfoPrint`, `0x401d9fa0` init, `0x401d9ffc` ID read, `0x401da104` sample read)
- **Display:** `ST7789` (`dispSt7789LcmHOpen`)
- **Wi-Fi:** Realtek `RTL8189ES`

## 2. SD-Card Boot Triggers & Firmware Update Verification

All SD-card mount hooks live in `0x4000a98c` (`SP5K_MSG_DISK_MOUNT_COMPLETE`):

1. **`D:\SPHOST.BRN` (`0x4000aad8`) — Firmware Flashing**
   - Opens `D:\SPHOST.BRN` on mount, closes it, and calls `0x400132e8` → `appFwUpdate` (`0x400131f8`) → `sp5k_isp_api` (`0x4044fe24`) → Card ISP (`0x4045ecc4` → `0x4045e990` → `0x4045fd50`).
   - **No signature or encryption:** `0x4045e2cc` only checks magic `"SUNP BURN FILE"` / `"ICAT BURN FILE"` and section headers (`SUNP BURN HDR 1/2/3`).
   - **Checksum check (`0x4045fd50..0x4045fe10`):** Calls `0x4063c25c` (`hal_flash/hal_flash_chksum.c`) to compute the 32-bit little-endian word sum across the entire `SPHOST.BRN` file — verified **`0x00000000`** on stock `V6_181205` (two's-complement word stored at `SPHOST.header + 0x1FC`). Even if nonzero, it **only logs `"BRN file chksum err:%08x\n"` and continues flashing**, though patching `0x1FC` keeps it 100% valid.
   - **`D:\MP.MRK` (`0x4001313c`):** After burning finishes, if `D:\MP.MRK` exists on the SD card, the updater keeps `D:\SPHOST.BRN` on the card (`"MP upgrade, won't delete file"`). Otherwise it deletes `D:\SPHOST.BRN` and powers off (`0x4043d454`).

2. **`D:\EISCAL.TXT` (`0x4000ab24`) — Zero-Flash Gyro Raw Capture Trigger**
   - If `D:\EISCAL.TXT` exists in the SD card root on mount, the camera automatically switches to state **`0x0c02`** (`EIS Calib Menu`, `appEISCalibState` @ `0x40024844`).
   - `0x400242d4` (`service/syscfg/app_is_cfg.c`) initializes the ICG-20660 gyro (`0x401d9fa0`), allocates `0x57E40` (360,000 bytes), polls raw 16-bit signed X/Y/Z gyro samples via `0x401da104(&t, &x, &y, &z)`, and writes **`D:\gyro.raw`** to the SD card.
   - **Actionable test on stock `TJT08302018_V6`:** Creating an empty `EISCAL.TXT` on a FAT32 SD card should immediately test whether your stock camera shares this exact trigger and verify live gyro readout without flashing.

## 3. Built-In RAW Bayer Capture Paths

There are **three** independent RAW-saving systems already compiled into V6:

### A. Continuous Live-View RAW Video Dumper (`cmdPrvRaw` / `pvraw` @ `0x404013c8`)
Located in `private/cmd_rawyuv.c`, registered in the CLI table at `0x408bcfc8` (`pvraw` = `0x404013c8`, `pvyuv` = `0x404011c8`):
- Syntax: `pvraw <opt> <sensor> <num>`
  - `opt`: `0` = stop, **`1` = continuous**, `2` = single frame
  - `sensor`: sensor index (`0` for main MN34110)
  - `num`: number of RAW frames to save (`0` = until disk full, e.g. `50` for our 5s @ 10fps milestone!)
- Spawns RTOS thread **`thrSaveRaw`** (`0x40401f14`), checks preview state (`0x404fbeb0`: logs `Frame size %d x %d fmt=0x%x`), grabs preview RAW frames from `bkpvRawFrameBuf` (`0x404cbc90`) / `savePrvRawFrm` (`0x404fa838` in `snap_saveprvfrm.c`), writes sequential **`%c:\Sen0-%05d.RAW`** files (`0x40401aec`), and returns the buffer via `pvBufUsedEntryReturn` (`0x404c27d0`).
- **This is the single cleanest entry point for our custom "Lab Capture" menu item:** calling `cmdPrvRaw` directly from a custom menu handler (with `opt=1`, `sensor=0`, `num=50`) reuses iCatch's own DMA/ISR/file-writer ring buffer!

### B. Still & View RAW Calibration Commands (`calib` @ `0x4001d7d0`)
Registered in the host CLI table at `0x406d9508` (`ae`, `awb`, `cdfs`, `snaphost`, `video`, `flash`, `calib`, `script`, `openfs`, `battery`):
- `calib save_vraw` (`0x4001d930..0x4001d9e4`) and `calib save_sraw` (`0x4001da3c..0x4001da90`) call:
  - `0x4043ee84(0, 1, 0)` (enable RAW capture config)
  - `0x4043ff24(0, 0x81, 1)` (`sp5kCalibrationCfgSet` — saves single still/view RAW frame directly to SD).

### C. Hidden `"CAMERA SETUP"` Calibration Menu (`appCalibState`, state `0x0900` @ `0x4001a9c0`)
Menu label table at `0x406d97e8`, rendered by `0x4001ab08`, action switch at `0x4001ad08`:
- `0`: `FW Update` → calls `appFwUpdate` (`0x400131f8`)
- `1`: `Factory Default` → calls `0x40011f8c`
- `2`: **`PV SaveRaw`** → toggles `calibData[6]` (from `A:\RO_RES\CALIB\CALIB.BIN`)
- `3`: **`CAP SaveRaw`** → toggles `calibData[7]`
- `4`: **`RawBatch Enable`** → toggles `calibData[10]` (uses `D:\RAW\RAWBATCH.TXT` @ `0x4002a344`)
- `5`: `Prefh Stamp` → toggles `calibData[11]`
- `6`: `AF Full Scan` → toggles `calibData[12]`

*Note:* State `0x0900` (`CALIBRATION`) has no normal user-facing button caller in stock V6 (only internal sub-calibration states return to `0x0900`), making `0x0900` trivial to enter either by hooking one menu item or via the `D:\EISCAL.TXT` state-change instruction at `0x4000ab78` (`movw r0, #0xc02` → `movw r0, #0x900`).

## 4. State Table Reference (`0x40893400`)

| State ID | Name | Handler VA |
|---|---|---|
| `0x0201` | `Video PV` | `0x40032dd8` |
| `0x0202` | `Video Rec` | `0x40031bdc` |
| `0x0900` | `CALIBRATION` | `0x4001a9c0` |
| `0x0a00` | `TEST_MAIN` (`appTBMain_State`) | `0x40024efc` |
| `0x0c00` | `Main Menu` (`appMenuState`) | `0x40042708` |
| `0x0c02` | `EIS Calib Menu` (`appEISCalibState`) | `0x40024844` |

## 5. Key SDK / OS Function Addresses (`offset3`, base `0x40000000`)

| VA | Role |
|---|---|
| `0x4067c8b4` | `printf` (UART debug log) |
| `0x405c1fb0` / `0x405c2004` / `0x405c1f38` | `sp5kFsFileOpen` / `sp5kFsFileRead` / `sp5kFsFileClose` |
| `0x405c1f80` / `0x405c228c` | `sp5kFsFileDelete` / `sp5kFsFileSizeGet` |
| `0x40009c8c` | `appStateChange(stateId, param)` |
| `0x400131f8` | `appFwUpdate()` |
| `0x404013c8` | `cmdPrvRaw(argc, argv)` — continuous/single live-view RAW saver |
| `0x40401f14` | `thrSaveRaw` — worker writing `D:\Sen0-%05d.RAW` |
| `0x4043ff24` | `sp5kCalibrationCfgSet` |
| `0x401d9fa0` / `0x401d9ffc` / `0x401da104` | ICG-20660 gyro init / ID / sample read |
| `0x400242d4` | `D:\gyro.raw` calibration recorder |
