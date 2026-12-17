# Open CinemaRAW for the AKASO V50 Pro

Open CinemaRAW is a firmware patch for the **V50 Pro V6**. It records Bayer video to microSD, saves DNG stills in-camera and gives you manual shutter and ISO control. All three work without soldering.

[Live demo](https://caylum-hudson.github.io/akaso-v50-hack/) · [Sample frames](#sample-frames) · [Build and install](#build-and-install) · [Convert a clip](#convert-a-clip) · [Engineering log](docs/engineering-log.md)

> [!WARNING]
> **V6 hardware only.** Check your camera revision before flashing. The builder requires the official `TJT12052018_V6` image, even if your V6 camera shipped with `TJT08302018_V6`. Never flash this on V4, V5 or an unknown revision. A failed update can brick the camera.

## What the camera records

| Mode | Output | Hardware result |
| --- | --- | --- |
| 1080p RAW | 1920 × 1080, 8-bit Bayer (.RVD) | 29.98 fps over 285 frames, no drops in that clip |
| 4K RAW | 3840 × 2176, compressed 12-bit RAW-ABC (.RVD) | 7.05 fps average over 64 frames |
| RAW photo | 4320 × 2416, 16-bit DNG container | Two consecutive 20.87 MB stills |
| H.265+ | Processed video with manual exposure | v10 targets 60 Mbps at 4K30 and 36 Mbps at 1080p30 |

The RAW measurements come from [C8 camera tests](docs/engineering-log.md). The 1080p run lasted about 9.5 seconds. Longer recordings depend on the card. For real-time 4K30, use H.265+. **v10** (`TJT12052018_CA`) adds a full-screen recording preview and puts the LCD to sleep after five seconds. Tap to wake it while recording.

## Sample frames

These two frames came from the same clip at ISO 200. White balance and display scaling stayed fixed. Increasing exposure from 1.95 to 7.81 ms raised the mean RAW value from 248.3 to 1043.8, a **4.20×** increase.

| Frame 5 · 1.95 ms | Frame 15 · 7.81 ms |
| --- | --- |
| ![Short exposure of a room](assets/samples/raw_2ms_iso200.jpg) | ![The same room with four times the exposure](assets/samples/raw_8ms_iso200.jpg) |

[Exposure measurements](assets/charts/exposure-linearity.svg) · [SD card benchmarks](assets/charts/sdio-write-benchmark.svg)

## Build and install

You need Python 3.9+, Clang with ARMv7 support and your own stock firmware. This repository contains the patch source and tools only. Run these commands from the repository root, replacing the example path.

```bash
python3 -m venv .venv
.venv/bin/python3 -m pip install -r requirements.txt
.venv/bin/python3 tools/build_cinema_raw.py --stock-brn /path/to/TJT12052018_V6/SPHOST.BRN
```

1. Keep the original image somewhere safe. Back up the card and fully charge the camera.
2. Copy **only** the generated `firmware/builds/V6_CINEMA_10/SPHOST.BRN` to the root of a compatible FAT32 or exFAT microSD card.
3. Insert the card with the camera off. Power on and leave the camera undisturbed until it shuts down. Check that the update file is gone before powering on again.
4. To return to stock, repeat with the original image if the camera can still run the updater. Recovery is not guaranteed.

## Camera controls

- **MODE** cycles through RAW video, RAW photo and H.265+. **SHUTTER** records, stops or takes a still.
- Tap **SH** or **ISO**. Use MODE to step down and SHUTTER to step up. Tap the same control again to leave edit mode. Shutter ranges from 1/30 to 1/4000 s and ISO from 100 to 3200.
- **MENU** opens capture, exposure, display and system settings. Use **SYS → SD TEST** to check write speed. The 16 MB test is a quick check, not a long recording trial.
- **PB** opens playback for RVD clips and DNG stills.

## Convert a clip

Camera DNG stills open directly. For video, copy the RVD file to your computer. This exports a CinemaDNG sequence and per-frame telemetry without requiring the macOS video encoder.

```bash
.venv/bin/python3 tools/decode_rvd.py CIN_000.RVD --out-dir out_cin000 --dng --no-png
```

For ProRes 422 HQ on macOS, compile the [Swift encoder](tools/make_prores_mov.swift) once. Allow space for temporary full-resolution frames.

```bash
swiftc -O tools/make_prores_mov.swift -o tools/make_prores_mov
.venv/bin/python3 tools/decode_rvd.py CIN_000.RVD --out-dir out_prores
# Or convert all clips in a folder
./tools/Convert_RAW_to_Video.command /path/to/clips
```

## How 1080p fits on the card

One 8-bit Bayer sample per pixel at 1920 × 1080 × 30 needs **62.2 MB/s** before headers. The camera wrote at 39.2 MB/s with the stock driver. Tuning the SD timing at 198 MHz brought a 32 MB write test to **64.26 MB/s**, with a bit-for-bit readback match.

The [camera code](firmware/src/cinema_raw.c) crops the 2160 × 1216 sensor feed before queuing frames in RAM. A separate writer drains the queue to SD. The buffer absorbs short stalls, but it cannot make up a sustained bandwidth deficit.

The [RAW-ABC decoder](tools/decode_v50_raw.py) reconstructs 12-bit values from block minima, ranges and quantised residuals. This compression is lossy. Exporting to a 16-bit DNG preserves the decoded values without adding sensor precision. Colour calibration remains approximate.

See the [firmware analysis](docs/v6-firmware-analysis.md), [build script](tools/build_cinema_raw.py), [clip decoder](tools/decode_rvd.py) and [engineering log](docs/engineering-log.md) for the implementation and test history.

[MIT licence](LICENSE) for the project code. AKASO stock firmware is excluded.
