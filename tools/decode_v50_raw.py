#!/usr/bin/env python3
"""
Exact vectorized decoder for iCatch V50 RAW-ABC (6-bit BTC-compressed 12-bit Bayer RAW)
reversed from read_rawabc @ 0x403c8af0 in AKASO V50 Pro V6 firmware.

Format (per 16x4 Bayer macroblock = 60 bytes, 16-byte aligned per 4-row stripe):
  4 sub-blocks of 15 bytes (120 bits LSB-first) each:
    - bits [0:12]   : min_val (12-bit unsigned)
    - bits [12:24]  : delta   (12-bit unsigned; max_val = min_val + delta)
    - bits [24:120] : 16 x 6-bit quantized samples q[0..15] in [0..63]
    - reconstructed : val = min_val + ((delta * q * 2 // 63) + 1) >> 1
  Sub-block 0: Green left  (y = y0 + i//4, x = x0 + 2*(i%4) + ((y+1)&1))
  Sub-block 1: Green right (y = y0 + i//4, x = x0 + 8 + 2*(i%4) + ((y+1)&1))
  Sub-block 2: Ch0 (R/B)   (y = y0 + 2*(i//8),     x = x0 + 2*(i%8))
  Sub-block 3: Ch2 (B/R)   (y = y0 + 2*(i//8) + 1, x = x0 + 2*(i%8) + 1)
"""
import argparse
import os
import numpy as np
from PIL import Image


def unpack_15byte_subblocks(raw_sub: np.ndarray) -> np.ndarray:
    """
    raw_sub: uint8 array of shape (..., 15)
    returns: uint16 array of shape (..., 16) with 12-bit reconstructed sensor values.
    """
    b = raw_sub.astype(np.uint32)
    # 12-bit min_val (bits 0..11) and 12-bit delta (bits 12..23)
    min_val = b[..., 0] | ((b[..., 1] & 0x0F) << 8)
    delta = (b[..., 1] >> 4) | (b[..., 2] << 4)

    # Remaining 12 bytes (b[..., 3:15]) = 96 bits = 16 x 6-bit LSB-first values
    # Group into 4 chunks of 3 bytes (24 bits = 4 x 6-bit values)
    q = np.empty(raw_sub.shape[:-1] + (16,), dtype=np.uint32)
    for g in range(4):
        b0 = b[..., 3 + g * 3 + 0]
        b1 = b[..., 3 + g * 3 + 1]
        b2 = b[..., 3 + g * 3 + 2]
        v24 = b0 | (b1 << 8) | (b2 << 16)
        q[..., g * 4 + 0] = v24 & 0x3F
        q[..., g * 4 + 1] = (v24 >> 6) & 0x3F
        q[..., g * 4 + 2] = (v24 >> 12) & 0x3F
        q[..., g * 4 + 3] = (v24 >> 18) & 0x3F

    # Exact formula from 0x403c8a8c:
    # val = min_val + (((delta * q * 2) // 63) + 1) >> 1
    vals = min_val[..., None] + ((((delta[..., None] * q * 2) // 63) + 1) >> 1)
    return vals.astype(np.uint16)


def decode_v50_raw(path: str, width: int = 4320, height: int = 2416) -> np.ndarray:
    raw = np.fromfile(path, dtype=np.uint8)
    blocks_x = (width + 15) // 16
    stripes_y = height // 4
    unpadded_stripe = blocks_x * 60
    stripe_bytes = (unpadded_stripe + 15) & ~15
    expected = stripe_bytes * stripes_y
    if raw.size != expected:
        raise ValueError(f"Size mismatch: got {raw.size}, expected {expected} for {width}x{height}")

    # Reshape into (stripes_y, stripe_bytes), drop stripe padding -> (stripes_y, blocks_x, 4, 15)
    stripes = raw.reshape(stripes_y, stripe_bytes)[:, :unpadded_stripe]
    subblocks = stripes.reshape(stripes_y, blocks_x, 4, 15)

    # Decode all 4 sub-blocks at once -> (stripes_y, blocks_x, 4, 16)
    vals = unpack_15byte_subblocks(subblocks)

    bayer = np.zeros((height, width), dtype=np.uint16)
    # Build tiled views of shape (stripes_y, 4, blocks_x, 16)
    # Sub-block 0: Green left (cols 0..7)
    g0 = vals[:, :, 0, :].reshape(stripes_y, blocks_x, 4, 4).transpose(0, 2, 1, 3)  # (sy, 4, bx, 4)
    # Sub-block 1: Green right (cols 8..15)
    g1 = vals[:, :, 1, :].reshape(stripes_y, blocks_x, 4, 4).transpose(0, 2, 1, 3)  # (sy, 4, bx, 4)
    # Sub-block 2: Ch0 (even rows 0,2, even cols 0,2,...,14)
    c0 = vals[:, :, 2, :].reshape(stripes_y, blocks_x, 2, 8).transpose(0, 2, 1, 3)  # (sy, 2, bx, 8)
    # Sub-block 3: Ch2 (odd rows 1,3, odd cols 1,3,...,15)
    c2 = vals[:, :, 3, :].reshape(stripes_y, blocks_x, 2, 8).transpose(0, 2, 1, 3)  # (sy, 2, bx, 8)

    bview = bayer.reshape(stripes_y, 4, blocks_x, 16)
    # Even rows (0, 2): c0 at even cols, g0/g1 at odd cols
    bview[:, 0::2, :, 0::2] = c0
    bview[:, 0::2, :, 1:8:2] = g0[:, 0::2, :, :]
    bview[:, 0::2, :, 9:16:2] = g1[:, 0::2, :, :]
    # Odd rows (1, 3): g0/g1 at even cols, c2 at odd cols
    bview[:, 1::2, :, 0:8:2] = g0[:, 1::2, :, :]
    bview[:, 1::2, :, 8:16:2] = g1[:, 1::2, :, :]
    bview[:, 1::2, :, 1::2] = c2

    return bayer


def quick_demosaic_preview(bayer: np.ndarray, pattern: str = "RGGB", black_level: float = None) -> Image.Image:
    """Fast 2x2 half-res demosaic (2160x1208) with gray-world WB and sRGB gamma for inspection."""
    f = bayer.astype(np.float32)
    if black_level is None:
        black_level = float(np.percentile(f, 0.2))
    f = np.maximum(f - black_level, 0.0)

    c00 = f[0::2, 0::2]
    c01 = f[0::2, 1::2]
    c10 = f[1::2, 0::2]
    c11 = f[1::2, 1::2]

    if pattern == "RGGB":
        R, G, B = c00, 0.5 * (c01 + c10), c11
    elif pattern == "BGGR":
        B, G, R = c00, 0.5 * (c01 + c10), c11
    elif pattern == "GRBG":
        G, R, B = 0.5 * (c00 + c11), c01, c10
    elif pattern == "GBRG":
        G, B, R = 0.5 * (c00 + c11), c01, c10
    else:
        raise ValueError(pattern)

    # Gray-world white balance on non-clipped midtones
    mask = (R < 3800) & (G < 3800) & (B < 3800) & (G > 20)
    if np.any(mask):
        g_mean = np.mean(G[mask])
        r_gain = g_mean / max(np.mean(R[mask]), 1.0)
        b_gain = g_mean / max(np.mean(B[mask]), 1.0)
    else:
        r_gain, b_gain = 1.6, 1.4

    rgb = np.stack([R * r_gain, G, B * b_gain], axis=-1)
    # Scale to 99.5th percentile
    hi = float(np.percentile(rgb, 99.5))
    rgb = np.clip(rgb / max(hi, 1.0), 0.0, 1.0)
    # sRGB gamma
    srgb = np.where(rgb <= 0.0031308, 12.92 * rgb, 1.055 * np.power(rgb, 1.0 / 2.4) - 0.055)
    img8 = np.clip(srgb * 255.0 + 0.5, 0, 255).astype(np.uint8)
    return Image.fromarray(img8), (black_level, r_gain, b_gain, hi)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("inputs", nargs="+")
    p.add_argument("--width", type=int, default=4320)
    p.add_argument("--height", type=int, default=2416)
    p.add_argument("--pattern", default="RGGB", choices=["RGGB", "BGGR", "GRBG", "GBRG"])
    p.add_argument("--save-npy", action="store_true")
    args = p.parse_args()

    for inp in args.inputs:
        bayer = decode_v50_raw(inp, args.width, args.height)
        c00, c01, c10, c11 = bayer[0::2, 0::2], bayer[0::2, 1::2], bayer[1::2, 0::2], bayer[1::2, 1::2]
        print(f"=== {inp} -> {bayer.shape[1]}x{bayer.shape[0]} 12-bit Bayer ===")
        print(f"  Overall min={bayer.min()} max={bayer.max()} mean={bayer.mean():.1f} p1={np.percentile(bayer,1):.1f} p99={np.percentile(bayer,99):.1f}")
        print(f"  Sub-pixel means: c00={c00.mean():.1f}  c01={c01.mean():.1f}  c10={c10.mean():.1f}  c11={c11.mean():.1f}")
        print(f"  G-channel match |c01-c10| mean diff: {np.abs(c01.astype(np.float32)-c10.astype(np.float32)).mean():.2f}")

        base = os.path.splitext(inp)[0]
        if args.save_npy:
            np.save(base + "_bayer12.npy", bayer)

        # Save both RGGB and BGGR previews if first check, or requested pattern
        img, stats = quick_demosaic_preview(bayer, pattern=args.pattern)
        out_png = f"{base}_{args.pattern}.png"
        img.save(out_png)
        print(f"  Saved {out_png} ({img.size[0]}x{img.size[1]})  BL={stats[0]:.1f} Rgain={stats[1]:.2f} Bgain={stats[2]:.2f}")


if __name__ == "__main__":
    main()
