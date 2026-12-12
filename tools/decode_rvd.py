#!/usr/bin/env python3
"""
Full-Resolution Decoder, Apple ProRes 422 HQ Video Encoder & CinemaDNG Exporter
for AKASO V50 Pro Open CinemaRAW files:
  - .RVD ("V50LAB03" 512B-aligned or legacy "V50LAB02"): 12-bit Bayer RAW video
  - .RVP ("V50RVP01"): Single-frame 12-bit Bayer RAW photo

Outputs:
  - Full-resolution (4320x2416 4.3K) broadcast-grade Apple ProRes 422 HQ (.mov)
    video playable natively in QuickTime, Finder, DaVinci Resolve & Final Cut Pro
  - Optional 16-bit uncompressed CinemaDNG / Adobe DNG 1.4 (.dng) sequence (--dng)
  - Full-resolution demosaiced PNG frames + per-frame gyro/exposure CSV telemetry
"""
import argparse
import os
import shutil
import struct
import subprocess
import numpy as np

from decode_v50_raw import decode_v50_raw

KNOWN_MODES = {
    9789632: (4320, 2416, "rawabc12"),   # 4.3K 16:9 12-bit RAW-ABC (full sensor)
    7833600: (3840, 2176, "rawabc12"),   # 4K UHD 12-bit RAW-ABC (SoC EIS-cropped, 512B aligned)
    7776000: (3840, 2160, "rawabc12"),   # 4K UHD 16:9 12-bit RAW-ABC
    2626560: (2160, 1216, "raw8"),       # 2K/1080p 8-bit Bayer (full sensor)
    2073600: (1920, 1080, "raw8"),       # 1080p 8-bit Bayer (SoC EIS-cropped, 512B aligned, 30fps!)
    2461696: (2160, 1216, "rawabc12"),   # 2K/1080p 12-bit RAW-ABC
}

CFA_PATTERNS = {
    "RGGB": bytes([0, 1, 1, 2]),
    "GRBG": bytes([1, 0, 2, 1]),
    "GBRG": bytes([1, 2, 0, 1]),
    "BGGR": bytes([2, 1, 1, 0]),
}


def guess_geometry(frame_bytes: int):
    if frame_bytes in KNOWN_MODES:
        return KNOWN_MODES[frame_bytes]
    candidates = []
    for W in range(640, 4800, 16):
        stripe = (((W + 15) // 16) * 60 + 15) & ~15
        if frame_bytes % stripe == 0:
            H = (frame_bytes // stripe) * 4
            if 360 <= H <= 3600 and 1.2 <= (W / H) <= 1.95:
                candidates.append((abs((W / H) - 16 / 9), W, H))
    if candidates:
        candidates.sort()
        return candidates[0][1], candidates[0][2], "rawabc12"
    raise ValueError(f"Unknown V50 frame size: {frame_bytes} bytes")


def expidx_to_sec(exp_idx: int) -> float:
    return 1.0 / (2.0 ** (exp_idx / 16.0))


def expidx_to_ms(exp_idx: int) -> float:
    return 1000.0 * expidx_to_sec(exp_idx)


def agcidx_to_iso(agc_idx: int) -> float:
    return 100.0 * (2.0 ** (agc_idx / 16.0))


def demosaic_rggb_fullres(bayer12: np.ndarray, bl: float, r_gain: float, b_gain: float, hi_scale: float) -> np.ndarray:
    """
    Fast vectorized FULL-RESOLUTION (H x W x 3) bilinear Bayer RGGB demosaic.
    Preserves all 4320 x 2416 pixels with zero downscaling!
    """
    f = np.maximum(bayer12.astype(np.float32) - bl, 0.0)
    p = np.pad(f, 1, mode="reflect")  # (H+2, W+2)
    H, W = f.shape

    # Precompute 4 neighbor averages over padded grid (indices [1:-1, 1:-1] = original pixels)
    horiz = 0.5 * (p[1:-1, 0:-2] + p[1:-1, 2:])
    vert  = 0.5 * (p[0:-2, 1:-1] + p[2:, 1:-1])
    cross = 0.25 * (p[1:-1, 0:-2] + p[1:-1, 2:] + p[0:-2, 1:-1] + p[2:, 1:-1])
    diag  = 0.25 * (p[0:-2, 0:-2] + p[0:-2, 2:] + p[2:, 0:-2] + p[2:, 2:])

    R = np.empty((H, W), dtype=np.float32)
    G = np.empty((H, W), dtype=np.float32)
    B = np.empty((H, W), dtype=np.float32)

    # RGGB layout:
    #   (even y, even x) = R
    #   (even y, odd  x) = Gr
    #   (odd  y, even x) = Gb
    #   (odd  y, odd  x) = B
    R[0::2, 0::2] = f[0::2, 0::2]
    R[0::2, 1::2] = horiz[0::2, 1::2]
    R[1::2, 0::2] = vert[1::2, 0::2]
    R[1::2, 1::2] = diag[1::2, 1::2]

    G[0::2, 0::2] = cross[0::2, 0::2]
    G[0::2, 1::2] = f[0::2, 1::2]
    G[1::2, 0::2] = f[1::2, 0::2]
    G[1::2, 1::2] = cross[1::2, 1::2]

    B[0::2, 0::2] = diag[0::2, 0::2]
    B[0::2, 1::2] = vert[0::2, 1::2]
    B[1::2, 0::2] = horiz[1::2, 0::2]
    B[1::2, 1::2] = f[1::2, 1::2]

    R *= r_gain
    B *= b_gain

    inv_hi = 1.0 / max(hi_scale, 1.0)
    rgb = np.clip(np.stack([R, G, B], axis=-1) * inv_hi, 0.0, 1.0)
    srgb = np.where(rgb <= 0.0031308, 12.92 * rgb, 1.055 * np.power(rgb, 1.0 / 2.4) - 0.055)
    return np.clip(srgb * 255.0 + 0.5, 0, 255).astype(np.uint8)


def write_dng(
    path: str,
    bayer12: np.ndarray,
    pattern: str = "RGGB",
    black_level: int = 0,
    white_level: int = 4095,
    r_gain: float = 1.45,
    b_gain: float = 1.65,
    exp_sec: float = 1.0 / 60.0,
    iso: int = 100,
    model: str = "AKASO V50 Pro CinemaRAW",
    make: str = "AKASO",
):
    """Write a standards-compliant 16-bit uncompressed DNG 1.4 / CinemaDNG file."""
    H, W = bayer12.shape
    raw_bytes = np.ascontiguousarray(bayer12, dtype="<u2").tobytes()

    def pack_val(ttype, values):
        if ttype == 1: return bytes(values)
        if ttype == 2: return values.encode("ascii") + b"\x00"
        if ttype == 3: return struct.pack(f"<{len(values)}H", *values)
        if ttype == 4: return struct.pack(f"<{len(values)}I", *values)
        if ttype == 5: return b"".join(struct.pack("<II", n, d) for n, d in values)
        if ttype == 10: return b"".join(struct.pack("<ii", n, d) for n, d in values)
        raise ValueError(ttype)

    cm1 = [
        (7800, 10000), (-2100, 10000), (-700, 10000),
        (-3600, 10000), (11800, 10000), (2000, 10000),
        (-500, 10000), (1400, 10000), (6800, 10000),
    ]
    as_shot_neutral = [
        (int(round(10000 / max(r_gain, 0.1))), 10000),
        (10000, 10000),
        (int(round(10000 / max(b_gain, 0.1))), 10000),
    ]
    exp_num = max(1, int(round(exp_sec * 1_000_000)))
    cfa = CFA_PATTERNS.get(pattern.upper(), CFA_PATTERNS["RGGB"])

    exif_entries = [
        (33434, 5, 1, pack_val(5, [(exp_num, 1_000_000)])),
        (34855, 3, 1, pack_val(3, [max(50, min(65535, int(iso)))])),
    ]

    ifd0_entries = [
        (254, 4, 1, pack_val(4, [0])),
        (256, 4, 1, pack_val(4, [W])),
        (257, 4, 1, pack_val(4, [H])),
        (258, 3, 1, pack_val(3, [16])),
        (259, 3, 1, pack_val(3, [1])),
        (262, 3, 1, pack_val(3, [32803])),
        (271, 2, len(make) + 1, pack_val(2, make)),
        (272, 2, len(model) + 1, pack_val(2, model)),
        (273, 4, 1, None),
        (274, 3, 1, pack_val(3, [1])),
        (277, 3, 1, pack_val(3, [1])),
        (278, 4, 1, pack_val(4, [H])),
        (279, 4, 1, pack_val(4, [len(raw_bytes)])),
        (284, 3, 1, pack_val(3, [1])),
        (305, 2, len("OpenCinemaRAW v10") + 1, pack_val(2, "OpenCinemaRAW v10")),
        (33421, 3, 2, pack_val(3, [2, 2])),
        (33422, 1, 4, cfa),
        (34665, 4, 1, None),
        (50706, 1, 4, bytes([1, 4, 0, 0])),
        (50707, 1, 4, bytes([1, 1, 0, 0])),
        (50708, 2, len(model) + 1, pack_val(2, model)),
        (50714, 3, 1, pack_val(3, [max(0, int(black_level))])),
        (50717, 4, 1, pack_val(4, [int(white_level)])),
        (50718, 5, 2, pack_val(5, [(1, 1), (1, 1)])),
        (50721, 10, 9, pack_val(10, cm1)),
        (50728, 5, 3, pack_val(5, as_shot_neutral)),
        (50778, 3, 1, pack_val(3, [21])),
    ]
    ifd0_entries.sort(key=lambda e: e[0])

    ifd0_off = 8
    extra_off = ifd0_off + 2 + 12 * len(ifd0_entries) + 4
    extra_blob = bytearray()
    resolved_ifd0 = []
    for tag, ttype, count, data_b in ifd0_entries:
        if data_b is None:
            resolved_ifd0.append((tag, ttype, count, None))
        elif len(data_b) <= 4:
            resolved_ifd0.append((tag, ttype, count, data_b.ljust(4, b"\x00")))
        else:
            while (extra_off + len(extra_blob)) % 4 != 0: extra_blob.append(0)
            ptr = extra_off + len(extra_blob)
            extra_blob.extend(data_b)
            resolved_ifd0.append((tag, ttype, count, struct.pack("<I", ptr)))

    while (extra_off + len(extra_blob)) % 4 != 0: extra_blob.append(0)
    exif_off = extra_off + len(extra_blob)
    exif_extra_off = exif_off + 2 + 12 * len(exif_entries) + 4
    exif_extra = bytearray()
    exif_table = bytearray(struct.pack("<H", len(exif_entries)))
    for tag, ttype, count, data_b in exif_entries:
        if len(data_b) <= 4:
            val_field = data_b.ljust(4, b"\x00")
        else:
            while (exif_extra_off + len(exif_extra)) % 4 != 0: exif_extra.append(0)
            ptr = exif_extra_off + len(exif_extra)
            exif_extra.extend(data_b)
            val_field = struct.pack("<I", ptr)
        exif_table.extend(struct.pack("<HHI", tag, ttype, count) + val_field)
    exif_table.extend(struct.pack("<I", 0))

    strip_off = exif_extra_off + len(exif_extra)
    pad_strip = (16 - (strip_off % 16)) % 16
    strip_off += pad_strip

    ifd0_table = bytearray(struct.pack("<H", len(resolved_ifd0)))
    for tag, ttype, count, val_field in resolved_ifd0:
        if tag == 273: val_field = struct.pack("<I", strip_off)
        elif tag == 34665: val_field = struct.pack("<I", exif_off)
        ifd0_table.extend(struct.pack("<HHI", tag, ttype, count) + val_field)
    ifd0_table.extend(struct.pack("<I", 0))

    with open(path, "wb") as out:
        out.write(struct.pack("<2sHI", b"II", 42, ifd0_off))
        out.write(ifd0_table)
        out.write(extra_blob)
        out.write(exif_table)
        out.write(exif_extra)
        if pad_strip: out.write(b"\x00" * pad_strip)
        out.write(raw_bytes)


def decode_payload(payload: bytes, W: int, H: int, fmt: str, out_dir: str, tag: str) -> np.ndarray:
    if fmt == "raw8":
        return np.frombuffer(payload, dtype=np.uint8).reshape(H, W).astype(np.uint16) * 16
    tmp_raw = os.path.join(out_dir, f"_tmp_{tag}.raw")
    with open(tmp_raw, "wb") as tf:
        tf.write(payload)
    try:
        bayer = decode_v50_raw(tmp_raw, W, H)
    finally:
        if os.path.exists(tmp_raw):
            os.remove(tmp_raw)
    return bayer


def estimate_wb(bayer: np.ndarray):
    ref = bayer.astype(np.float32)
    bl = float(np.percentile(ref, 0.2))
    sub = np.maximum(ref - bl, 0.0)
    R0, G0, B0 = sub[0::2, 0::2], 0.5 * (sub[0::2, 1::2] + sub[1::2, 0::2]), sub[1::2, 1::2]
    mask = (R0 < 3800) & (G0 < 3800) & (B0 < 3800) & (G0 > 15)
    if np.any(mask):
        gm = float(np.mean(G0[mask]))
        r_gain = gm / max(float(np.mean(R0[mask])), 1.0)
        b_gain = gm / max(float(np.mean(B0[mask])), 1.0)
    else:
        r_gain, b_gain = 1.4, 1.6
    return bl, r_gain, b_gain


def decode_rvp(rvp_file: str, out_dir: str, args):
    from PIL import Image
    with open(rvp_file, "rb") as f:
        hdr = f.read(64)
        magic, build, fbytes, t_ms, live_exp, live_agc, gx, gy, gz, flags, sd_x10, sh_idx, iso_idx, _ = (
            struct.unpack("<8s16sIIiihhhHIIII", hdr)
        )
        assert magic == b"V50RVP01", f"Bad RVP magic: {magic!r}"
        payload = f.read(fbytes)
        assert len(payload) == fbytes

    W, H, fmt = guess_geometry(fbytes)
    bayer = decode_payload(payload, W, H, fmt, out_dir, "rvp")
    bl, r_gain, b_gain = estimate_wb(bayer)
    hi = float(np.percentile(np.maximum(bayer.astype(np.float32) - bl, 0.0), 99.5))

    stem = os.path.splitext(os.path.basename(rvp_file))[0]
    dng_path = os.path.join(out_dir, f"{stem}.dng")
    png_path = os.path.join(out_dir, f"{stem}.png")
    write_dng(
        dng_path, bayer, pattern=args.pattern, black_level=int(round(bl)),
        white_level=4095, r_gain=r_gain, b_gain=b_gain,
        exp_sec=expidx_to_sec(live_exp), iso=int(round(agcidx_to_iso(live_agc))),
    )
    img8 = demosaic_rggb_fullres(bayer, bl, r_gain, b_gain, hi)
    Image.fromarray(img8).save(png_path)
    print(f"Wrote FULL-RES {W}x{H} DNG: {dng_path}")
    print(f"Wrote FULL-RES {W}x{H} PNG: {png_path}")


def main():
    from PIL import Image
    p = argparse.ArgumentParser()
    p.add_argument("input_file", help="Path to CIN_xxx.RVD, LAB_xxx.RVD, or RVP_xxx.RVP")
    p.add_argument("--out-dir", help="Output directory")
    p.add_argument("--mov-out", help="Optional explicit path for full-res Apple ProRes 422 HQ .mov")
    p.add_argument("--fps", type=float, default=0.0, help="Override output video FPS (0 = measured avg FPS)")
    p.add_argument("--pattern", default="RGGB")
    p.add_argument("--dng", action="store_true", help="Also export 16-bit CinemaDNG (.dng) sequence")
    p.add_argument("--no-png", action="store_true", help="Skip PNG/video rendering")
    p.add_argument("--keep-png", action="store_true", help="Keep per-frame PNGs after .mov encoding")
    p.add_argument("--save-npy", action="store_true", help="Also save 12-bit linear Bayer .npy per frame")
    p.add_argument("--max-frames", type=int, default=0, help="Limit decoded frames (0 = all)")
    args = p.parse_args()

    out_dir = args.out_dir or os.path.splitext(args.input_file)[0] + "_decoded"
    os.makedirs(out_dir, exist_ok=True)

    with open(args.input_file, "rb") as f:
        magic8 = f.read(8)

    if magic8 == b"V50RVP01":
        decode_rvp(args.input_file, out_dir, args)
        return

    is_v3 = (magic8 == b"V50LAB03")
    fhdr_sz = 512 if is_v3 else 64
    rhdr_sz = 512 if is_v3 else 32
    expected_fmagic = b"FRM3" if is_v3 else b"FRM0"

    with open(args.input_file, "rb") as f:
        fhdr = f.read(fhdr_sz)
        magic, build, req_frames, ae_mode, exp1, iso, fld6, fld7, frame_bytes, dur_ms = struct.unpack_from(
            "<8s16sIIiiIIII", fhdr, 0
        )
        assert magic in (b"V50LAB02", b"V50LAB03"), f"Bad RVD magic: {magic!r}"
        W, H, fmt = guess_geometry(frame_bytes)
        build_str = build.rstrip(b"\x00").decode("ascii", "ignore")
        print(f"=== {args.input_file} ===")
        print(f"  Build       : {build_str} ({'512B-aligned v3' if is_v3 else 'v2'})")
        print(f"  Geometry    : {W} x {H} {fmt} {args.pattern} Bayer ({frame_bytes:,} B/frame)")
        print(f"  CinemaRAW   : frames={req_frames}, drops={fld6}, SDIO={fld7 / 10.0:.1f} MHz, "
              f"dur={dur_ms} ms, exp={exp1} ({expidx_to_ms(exp1):.2f} ms), ISO~{agcidx_to_iso(iso):.0f}")

        frames_meta = []
        frames_bayer = []
        idx = 0
        while True:
            rhdr = f.read(rhdr_sz)
            if len(rhdr) < rhdr_sz:
                break
            fmagic, fidx, t_ms, fbytes, live_exp, live_agc, gx, gy, gz, flags = struct.unpack_from(
                "<4sIIIiihhhH", rhdr, 0
            )
            assert fmagic == expected_fmagic, f"Bad frame header at idx={idx}: {fmagic!r}"
            payload = f.read(fbytes)
            if len(payload) < fbytes:
                print(f"  [WARN] Truncated final frame {fidx}: got {len(payload)}/{fbytes} B")
                break
            frames_meta.append((fidx, t_ms, fbytes, live_exp, live_agc, gx, gy, gz, flags))
            bayer = decode_payload(payload, W, H, fmt, out_dir, f"{fidx:04d}")
            frames_bayer.append(bayer)
            if args.save_npy:
                np.save(os.path.join(out_dir, f"frame_{fidx:04d}_bayer12.npy"), bayer)
            idx += 1
            if args.max_frames and idx >= args.max_frames:
                break

    if not frames_meta:
        print("No complete frames found.")
        return

    bl, r_gain, b_gain = estimate_wb(frames_bayer[len(frames_bayer) // 2])
    hi_global = max(float(np.percentile(np.maximum(b.astype(np.float32) - bl, 0.0), 99.5)) for b in frames_bayer)

    dng_dir = os.path.join(out_dir, "CinemaDNG") if args.dng else None
    if dng_dir:
        os.makedirs(dng_dir, exist_ok=True)

    print(f"\nDecoded {len(frames_meta)} consecutive FULL-RES {W}x{H} RAW frames:")
    print(f"{'Idx':>4s} {'Time(ms)':>9s} {'dt(ms)':>7s} {'ExpIdx':>7s} {'AgcIdx':>7s} {'Mean12b':>8s} {'CenterG':>8s} {'Gyro(X,Y,Z)':>22s} {'Flg':>3s}")
    t0 = frames_meta[0][1]
    prev_t = None
    dts = []
    csv_lines = ["frame_idx,timestamp_ms,dt_ms,live_exp,live_agc,mean_12b,center_g,gx,gy,gz,flags"]
    png_paths = []

    for i, (m, bayer) in enumerate(zip(frames_meta, frames_bayer)):
        fidx, t_ms, fbytes, live_exp, live_agc, gx, gy, gz, flags = m
        dt = (t_ms - prev_t) if prev_t is not None else 0
        if prev_t is not None:
            dts.append(dt)
        prev_t = t_ms

        mean_all = float(bayer.mean())
        cy, cx = H // 2, W // 2
        center_g = float(bayer[cy-100:cy+100:2, cx-99:cx+100:2].mean())
        print(f"{fidx:4d} {t_ms-t0:9d} {dt:7d} {live_exp:7d} {live_agc:7d} {mean_all:8.1f} {center_g:8.1f} "
              f"({gx:6d},{gy:6d},{gz:6d}) {flags:3d}")
        csv_lines.append(f"{fidx},{t_ms},{dt},{live_exp},{live_agc},{mean_all:.2f},{center_g:.2f},{gx},{gy},{gz},{flags}")

        if dng_dir:
            write_dng(
                os.path.join(dng_dir, f"frame_{i:05d}.dng"),
                bayer, pattern=args.pattern, black_level=int(round(bl)),
                white_level=4095, r_gain=r_gain, b_gain=b_gain,
                exp_sec=expidx_to_sec(live_exp), iso=int(round(agcidx_to_iso(live_agc))),
            )
        if not args.no_png:
            img8 = demosaic_rggb_fullres(bayer, bl, r_gain, b_gain, hi_global)
            pp = os.path.join(out_dir, f"frame_{i:04d}.png")
            Image.fromarray(img8).save(pp)
            png_paths.append(pp)

    open(os.path.join(out_dir, "telemetry.csv"), "w").write("\n".join(csv_lines) + "\n")

    if dts:
        avg_dt = sum(dts) / len(dts)
        fps = 1000.0 / avg_dt if avg_dt > 0 else 0
        mb_s = (frame_bytes / (1024 * 1024)) * fps
        print(f"\nSustained RAW video rate: {fps:.2f} fps (avg dt={avg_dt:.1f} ms, min={min(dts)} ms, max={max(dts)} ms, {mb_s:.1f} MB/s)")

    if not args.no_png and png_paths:
        fps_out = args.fps if args.fps > 0 else (max(1.0, round(1000.0 / (sum(dts) / len(dts)), 2)) if dts else 6.0)
        stem = os.path.splitext(os.path.basename(args.input_file))[0]
        mov_path = args.mov_out or os.path.join(out_dir, f"{stem}.mov")
        prores_bin = os.path.join(os.path.dirname(os.path.abspath(__file__)), "make_prores_mov")
        if os.path.exists(prores_bin):
            subprocess.run([prores_bin, mov_path, f"{fps_out:.2f}"] + png_paths, check=True)
            if not args.keep_png and args.mov_out:
                for pp in png_paths:
                    if os.path.exists(pp): os.remove(pp)
        elif shutil.which("ffmpeg"):
            subprocess.run([
                "ffmpeg", "-y", "-framerate", f"{fps_out:.2f}",
                "-i", os.path.join(out_dir, "frame_%04d.png"),
                "-c:v", "prores_ks", "-profile:v", "3", "-pix_fmt", "yuv422p10le",
                mov_path
            ], check=True)
        else:
            print(
                f"Note: Decoded PNG frames saved to {out_dir}. "
                f"To encode Apple ProRes 422 HQ (.mov), install ffmpeg or compile:\n"
                f"  swiftc -O tools/make_prores_mov.swift -o tools/make_prores_mov"
            )


if __name__ == "__main__":
    main()
