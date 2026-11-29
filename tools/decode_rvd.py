#!/usr/bin/env python3
"""
Decoder & Telemetry Analyzer for AKASO V50 Pro Lab v2 RAW Video (.RVD) files.

Parses the 64-byte RvdFileHeader and consecutive (32-byte RvdFrameHeader + V50 RAW-ABC) frames,
prints timing / FPS / exposure / ISO / gyro / linear RAW signal stats, and optionally decodes
all frames into demosaiced PNGs + an MP4 preview video (if ffmpeg is installed).
"""
import argparse
import math
import os
import shutil
import struct
import subprocess
import numpy as np

from decode_v50_raw import decode_v50_raw, quick_demosaic_preview

# Known MN34110 frame byte sizes -> (width, height, fmt)
KNOWN_MODES = {
    9789632: (4320, 2416, "rawabc12"),   # 16:9 full-width 4K+ 12-bit RAW-ABC
    7776000: (3840, 2160, "rawabc12"),   # 16:9 4K 12-bit RAW-ABC
    2626560: (2160, 1216, "raw8"),       # 16:9 2x2 binned 1080p60 8-bit Bayer
    2461696: (2160, 1216, "rawabc12"),   # 16:9 2x2 binned 12-bit RAW-ABC
}


def guess_geometry(frame_bytes: int):
    if frame_bytes in KNOWN_MODES:
        return KNOWN_MODES[frame_bytes]
    # Search exact V50 RAW-ABC stripe alignment: (((ceil(W/16)*60)+15)&~15) * (H//4) == frame_bytes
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


def expidx_to_ms(exp_idx: int) -> float:
    return 1000.0 / (2.0 ** (exp_idx / 16.0))


def agcidx_to_iso(agc_idx: int) -> float:
    return 100.0 * (2.0 ** (agc_idx / 16.0))


def main():
    p = argparse.ArgumentParser()
    p.add_argument("rvd_file", help="Path to LAB_xxx.RVD")
    p.add_argument("--out-dir", help="Output directory for decoded frames / MP4")
    p.add_argument("--pattern", default="RGGB")
    p.add_argument("--save-npy", action="store_true", help="Also save 12-bit linear Bayer .npy per frame")
    p.add_argument("--max-frames", type=int, default=0, help="Limit decoded frames (0 = all)")
    args = p.parse_args()

    out_dir = args.out_dir or os.path.splitext(args.rvd_file)[0] + "_decoded"
    os.makedirs(out_dir, exist_ok=True)

    with open(args.rvd_file, "rb") as f:
        fhdr = f.read(64)
        magic, build, req_frames, ae_mode, exp1, iso, step_at, exp2, frame_bytes = struct.unpack_from(
            "<8s16sIIiiIiI", fhdr, 0
        )
        assert magic == b"V50LAB02", f"Bad RVD magic: {magic!r}"
        W, H, fmt = guess_geometry(frame_bytes)
        print(f"=== {args.rvd_file} ===")
        build_str = build.rstrip(b"\x00").decode("ascii", "ignore")
        print(f"  Build       : {build_str}")
        print(f"  Geometry    : {W} x {H} {fmt} RGGB Bayer ({frame_bytes:,} B/frame)")
        print(f"  Config      : req_frames={req_frames}, ae_mode={'MANUAL' if ae_mode==0 else 'AUTO'}, "
              f"exp1={exp1} ({expidx_to_ms(exp1):.2f} ms), iso_idx={iso} (~ISO {agcidx_to_iso(iso):.0f}), "
              f"step_at={step_at}, exp2={exp2} ({expidx_to_ms(exp2):.2f} ms)")

        frames_meta = []
        frames_bayer = []
        idx = 0
        while True:
            rhdr = f.read(32)
            if len(rhdr) < 32:
                break
            fmagic, fidx, t_ms, fbytes, live_exp, live_agc, gx, gy, gz, flags = struct.unpack(
                "<4sIIIiihhhH", rhdr
            )
            assert fmagic == b"FRM0", f"Bad frame header at idx={idx}: {fmagic!r}"
            payload = f.read(fbytes)
            if len(payload) < fbytes:
                print(f"  [WARN] Truncated final frame {fidx}: got {len(payload)}/{fbytes} B")
                break
            frames_meta.append((fidx, t_ms, fbytes, live_exp, live_agc, gx, gy, gz, flags))

            if fmt == "raw8":
                bayer = np.frombuffer(payload, dtype=np.uint8).reshape(H, W).astype(np.uint16) * 16
            else:
                tmp_raw = os.path.join(out_dir, f"_tmp_{fidx:04d}.raw")
                with open(tmp_raw, "wb") as tf:
                    tf.write(payload)
                bayer = decode_v50_raw(tmp_raw, W, H)
                os.remove(tmp_raw)
            frames_bayer.append(bayer)

            if args.save_npy:
                np.save(os.path.join(out_dir, f"frame_{fidx:04d}_bayer12.npy"), bayer)

            idx += 1
            if args.max_frames and idx >= args.max_frames:
                break

    if not frames_meta:
        print("No complete frames found.")
        return

    print(f"\nDecoded {len(frames_meta)} consecutive RAW frames:")
    print(f"{'Idx':>4s} {'Time(ms)':>9s} {'dt(ms)':>7s} {'ExpIdx':>7s} {'AgcIdx':>7s} {'Mean12b':>8s} {'CenterG':>8s} {'Gyro(X,Y,Z)':>22s} {'Flg':>3s}")
    t0 = frames_meta[0][1]
    prev_t = None
    dts = []
    # Lock white balance / scaling across the clip using frame 0 (or brightest non-clipped frame)
    # so exposure changes are visibly preserved in the rendered video!
    ref_bayer = frames_bayer[len(frames_bayer) // 2].astype(np.float32)
    bl = float(np.percentile(ref_bayer, 0.2))
    ref_sub = np.maximum(ref_bayer - bl, 0.0)
    R0, G0, B0 = ref_sub[0::2, 0::2], 0.5 * (ref_sub[0::2, 1::2] + ref_sub[1::2, 0::2]), ref_sub[1::2, 1::2]
    mask = (R0 < 3800) & (G0 < 3800) & (B0 < 3800) & (G0 > 15)
    if np.any(mask):
        gm = float(np.mean(G0[mask]))
        r_gain = gm / max(float(np.mean(R0[mask])), 1.0)
        b_gain = gm / max(float(np.mean(B0[mask])), 1.0)
    else:
        r_gain, b_gain = 1.4, 1.6
    # Global highlight scale from 99.5th percentile of brightest frame
    hi_global = max(float(np.percentile(np.maximum(b.astype(np.float32) - bl, 0.0), 99.5)) for b in frames_bayer)

    csv_lines = ["frame_idx,timestamp_ms,dt_ms,live_exp,live_agc,mean_12b,center_g,gx,gy,gz,flags"]
    for i, (m, bayer) in enumerate(zip(frames_meta, frames_bayer)):
        fidx, t_ms, fbytes, live_exp, live_agc, gx, gy, gz, flags = m
        dt = (t_ms - prev_t) if prev_t is not None else 0
        if prev_t is not None:
            dts.append(dt)
        prev_t = t_ms

        mean_all = float(bayer.mean())
        cy, cx = H // 2, W // 2
        patch = bayer[cy-100:cy+100:2, cx-100+1:cx+100:2]  # Gr center patch
        center_g = float(patch.mean())
        print(f"{fidx:4d} {t_ms-t0:9d} {dt:7d} {live_exp:7d} {live_agc:7d} {mean_all:8.1f} {center_g:8.1f} "
              f"({gx:6d},{gy:6d},{gz:6d}) {flags:3d}")
        csv_lines.append(f"{fidx},{t_ms},{dt},{live_exp},{live_agc},{mean_all:.2f},{center_g:.2f},{gx},{gy},{gz},{flags}")

        # Render consistent-exposure PNG for video
        f = np.maximum(bayer.astype(np.float32) - bl, 0.0)
        R = f[0::2, 0::2] * r_gain
        G = 0.5 * (f[0::2, 1::2] + f[1::2, 0::2])
        B = f[1::2, 1::2] * b_gain
        rgb = np.clip(np.stack([R, G, B], axis=-1) / max(hi_global, 1.0), 0.0, 1.0)
        srgb = np.where(rgb <= 0.0031308, 12.92 * rgb, 1.055 * np.power(rgb, 1.0 / 2.4) - 0.055)
        img8 = np.clip(srgb * 255.0 + 0.5, 0, 255).astype(np.uint8)
        from PIL import Image
        Image.fromarray(img8).save(os.path.join(out_dir, f"frame_{i:04d}.png"))

    csv_path = os.path.join(out_dir, "telemetry.csv")
    open(csv_path, "w").write("\n".join(csv_lines) + "\n")

    if dts:
        avg_dt = sum(dts) / len(dts)
        fps = 1000.0 / avg_dt if avg_dt > 0 else 0
        mb_s = (frame_bytes / (1024 * 1024)) * fps
        print(f"\nSustained RAW video rate: {fps:.2f} fps (avg dt={avg_dt:.1f} ms, min={min(dts)} ms, max={max(dts)} ms, {mb_s:.1f} MB/s)")

    if shutil.which("ffmpeg"):
        fps_out = max(1.0, round(1000.0 / (sum(dts) / len(dts)), 2)) if dts else 10.0
        mp4_path = os.path.join(out_dir, "raw_video_preview.mp4")
        subprocess.run([
            "ffmpeg", "-y", "-framerate", str(fps_out),
            "-i", os.path.join(out_dir, "frame_%04d.png"),
            "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "18",
            mp4_path
        ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        print(f"Encoded MP4 preview: {mp4_path} (@ {fps_out:.2f} fps)")


if __name__ == "__main__":
    main()
