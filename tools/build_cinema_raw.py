#!/usr/bin/env python3
"""
Compile firmware/src/cinema_raw.c (ARMv7-A soft-float, 0 NEON/VFP) and inject into
stock V6_181205 SPHOST.BRN to build AKASO V50 Pro Open CinemaRAW v10 (TJT12052018_CA).

Hooks & patches installed:
  1. SDIO 198 MHz SDR104 unlock   : 0x40001518, 0x4000154C, 0x40001554 -> 0xD0C0
  2. H.265+ / H.264+ bitrates     : 0x40895754 (60 Mbps 4K30), 0x40895766 (75 Mbps 4K30)
  3. Hook K (Physical/Touch Keys) : 0x4003251C -> key_trampoline -> cinema_on_key
  4. Hook A (Shutter Capture)     : 0x400325D0 -> shutter_trampoline -> cinema_on_shutter
  5. Hook B (RAW Frame Callback)  : 0x40401D70 -> bl cinema_on_raw_frame
  6. Skip stock preview touch UI  : 0x400358B8 -> nop
  7. Hook C (LUMIX Viewfinder UI) : 0x400358CC -> b cinema_on_osd_draw
  8. Hook D (LUMIX H.265+ Rec UI) : 0x400358E0 -> b cinema_on_h265_rec_osd

Three verified 0-caller dead UART/test caves (30,184 B total):
  - Cave 1 (core + UI + PB): 0x403E5300..0x403EB940 (26,176 B)
  - Cave 2 (.text.dng)     : 0x403C2D00..0x403C37A0 (2,720 B)
  - Cave 3 (.text.sdio)    : 0x40026700..0x40026C08 (1,288 B)
"""
import argparse
import os
import struct
import subprocess
import sys
import capstone

BASE = 0x40000000
DEFAULT_STOCK_BRN = (
    "firmware/extracted/AKASO_V50 Pro_20181205_V6/"
    "AKASO_V50 Pro_20181205_V6/AKASO_V50 Pro_20181205_V6/SPHOST.BRN"
)
SRC_C = "firmware/src/cinema_raw.c"
DEFAULT_OUT_DIR = "firmware/builds/V6_CINEMA_10"
BUILD_VER = b"TJT12052018_CA\x00"

VA_VERSION_STR      = 0x407C94EB
VA_HOOK_KEY         = 0x4003251C
VA_HOOK_KEY_CONT    = 0x40032520
VA_HOOK_SHUTTER     = 0x400325D0
VA_VIDEOREC_CONT    = 0x400325F8
VA_VIDEOPV_EPILOGUE = 0x400326C4
VA_HOOK_FRAME       = 0x40401D70
VA_SKIP_STOCK_TP    = 0x400358B8
VA_HOOK_OSD         = 0x400358CC
VA_HOOK_REC_OSD     = 0x400358E0  # appVideoRecOsdShow -> LUMIX H.265+ rec HUD

VA_SD_CAP_1         = 0x40001518
VA_SD_CAP_2         = 0x4000154C
VA_SD_CAP_3         = 0x40001554
VA_BR_H265_TBL      = 0x40895754  # 18 B: H.265 bitrate table (x 0.5 Mbps)
VA_BR_H264_TBL      = 0x40895766  # 18 B: H.264 bitrate table (x 1.0 Mbps)

VA_CAVE1_START      = 0x403E5300
VA_CAVE1_END        = 0x403EB940  # 26,176 B — verified 0-ref dead UART gamma test cave!
VA_CAVE2_START      = 0x403C2D00
VA_CAVE2_END        = 0x403C37A0  # 2,720 B — .text.dng direct Adobe DNG 1.4 encoder
VA_CAVE3_START      = 0x40026700
VA_CAVE3_END        = 0x40026C08  # 1,288 B — .text.sdio 198 MHz Q2 tuner (verified L1..L9)


def enc_b(pc, target, link=False, cond=0xE):
    delta = target - (pc + 8)
    assert delta % 4 == 0, f"Unaligned branch 0x{pc:x} -> 0x{target:x}"
    imm24 = delta >> 2
    assert -(1 << 23) <= imm24 < (1 << 23), f"Branch out of range: 0x{delta:x}"
    op = 0x0B000000 if link else 0x0A000000
    return (cond << 28) | op | (imm24 & 0x00FFFFFF)


def enc_mov_imm(rd, imm8, rot=0, cond=0xE):
    return (cond << 28) | 0x03A00000 | (rd << 12) | (rot << 8) | imm8


def enc_mov_reg(rd, rm, cond=0xE):
    return (cond << 28) | 0x01A00000 | (rd << 12) | rm


def enc_movw(rd, imm16, cond=0xE):
    imm4 = (imm16 >> 12) & 0xF
    imm12 = imm16 & 0xFFF
    return (cond << 28) | 0x03000000 | (imm4 << 16) | (rd << 12) | imm12


def enc_movt(rd, imm16, cond=0xE):
    imm4 = (imm16 >> 12) & 0xF
    imm12 = imm16 & 0xFFF
    return (cond << 28) | 0x03400000 | (imm4 << 16) | (rd << 12) | imm12


def enc_cmp_imm(rn, imm8, cond=0xE):
    return (cond << 28) | 0x03500000 | (rn << 16) | imm8


def enc_cmp_reg(rn, rm, cond=0xE):
    return (cond << 28) | 0x01500000 | (rn << 16) | rm


def link_elf32_arm_tri(obj_path, base1_va, base2_va, base3_va):
    """Deterministic 3-cave ELF32 ARM32 static linker (.text.dng -> cave2, .text.sdio -> cave3, rest -> cave1)."""
    data = open(obj_path, "rb").read()
    assert data[:4] == b"\x7fELF" and data[4] == 1 and data[5] == 1, "Need ELF32 LE"
    e_shoff, = struct.unpack_from("<I", data, 32)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 46)

    shdrs = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        fields = struct.unpack_from("<10I", data, off)
        shdrs.append({
            "idx": i, "sh_name": fields[0], "sh_type": fields[1], "sh_flags": fields[2],
            "sh_addr": fields[3], "sh_offset": fields[4], "sh_size": fields[5],
            "sh_link": fields[6], "sh_info": fields[7], "sh_addralign": fields[8],
            "sh_entsize": fields[9],
        })

    shstr_off = shdrs[e_shstrndx]["sh_offset"]
    def read_str(tbl_off, idx):
        end = data.find(b"\x00", tbl_off + idx)
        return data[tbl_off + idx:end].decode("ascii", "ignore")

    for sh in shdrs:
        sh["name"] = read_str(shstr_off, sh["sh_name"])

    alloc_secs = [
        sh for sh in shdrs
        if (sh["sh_flags"] & 0x2) and sh["sh_size"] > 0 and sh["sh_type"] == 1
    ]
    for sh in shdrs:
        if (sh["sh_flags"] & 0x2) and sh["sh_type"] == 8 and sh["sh_size"] > 0:
            raise RuntimeError(f"Unexpected NOBITS section {sh['name']} ({sh['sh_size']} B) — move into CinemaState!")

    sec_va = {}
    sec_cave = {}
    exec_ranges = []  # (cid, start_va, size) for SHF_EXECINSTR sections only
    blobs = {1: bytearray(), 2: bytearray(), 3: bytearray()}
    bases = {1: base1_va, 2: base2_va, 3: base3_va}
    curs  = {1: base1_va, 2: base2_va, 3: base3_va}

    for sh in alloc_secs:
        align = max(4, sh["sh_addralign"])
        if sh["name"].startswith(".text.dng") or sh["name"].startswith(".rodata.write_native_dng"):
            cid = 2
        elif sh["name"].startswith(".text.sdio"):
            cid = 3
        else:
            cid = 1
        while curs[cid] % align != 0:
            blobs[cid].append(0); curs[cid] += 1
        sec_va[sh["idx"]] = curs[cid]
        sec_cave[sh["idx"]] = cid
        if sh["sh_flags"] & 0x4:  # SHF_EXECINSTR
            exec_ranges.append((cid, curs[cid], sh["sh_size"]))
        blobs[cid].extend(data[sh["sh_offset"]:sh["sh_offset"] + sh["sh_size"]])
        curs[cid] += sh["sh_size"]

    for cid in (1, 2, 3):
        while len(blobs[cid]) % 4 != 0:
            blobs[cid].append(0); curs[cid] += 1

    symtab_sh = next(sh for sh in shdrs if sh["sh_type"] == 2)
    strtab_off = shdrs[symtab_sh["sh_link"]]["sh_offset"]
    syms = []
    for off in range(symtab_sh["sh_offset"], symtab_sh["sh_offset"] + symtab_sh["sh_size"], 16):
        st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from("<IIIBBH", data, off)
        name = read_str(strtab_off, st_name)
        va = (sec_va[st_shndx] + st_value) if st_shndx in sec_va else None
        syms.append({"name": name, "value": st_value, "shndx": st_shndx, "va": va, "info": st_info})

    for sh in shdrs:
        if sh["sh_type"] != 9:
            continue
        target_sec = sh["sh_info"]
        if target_sec not in sec_va:
            continue
        t_base_va = sec_va[target_sec]
        cid = sec_cave[target_sec]
        blob = blobs[cid]
        c_base = bases[cid]

        for off in range(sh["sh_offset"], sh["sh_offset"] + sh["sh_size"], 8):
            r_offset, r_info = struct.unpack_from("<II", data, off)
            r_type = r_info & 0xFF
            r_sym = r_info >> 8
            sym = syms[r_sym]
            if sym["va"] is None:
                raise RuntimeError(f"Undefined external symbol in cinema_raw.c: {sym['name']!r}")
            S = sym["va"]
            P = t_base_va + r_offset
            b_off = P - c_base
            w, = struct.unpack_from("<I", blob, b_off)

            if r_type in (28, 29, 1):
                addend = w & 0x00FFFFFF
                if addend & 0x00800000:
                    addend -= 0x01000000
                addend <<= 2
                disp = S + addend - P
                assert disp % 4 == 0
                imm24 = (disp >> 2) & 0x00FFFFFF
                w = (w & 0xFF000000) | imm24
                struct.pack_into("<I", blob, b_off, w)
            elif r_type == 2:
                struct.pack_into("<I", blob, b_off, (w + S) & 0xFFFFFFFF)
            elif r_type == 43:  # R_ARM_MOVW_ABS_NC
                imm4 = (w >> 16) & 0xF
                imm12 = w & 0xFFF
                A = (imm4 << 12) | imm12
                if A & 0x8000: A -= 0x10000
                val = (S + A) & 0xFFFF
                w = (w & 0xFFF0F000) | (((val >> 12) & 0xF) << 16) | (val & 0xFFF)
                struct.pack_into("<I", blob, b_off, w)
            elif r_type == 44:  # R_ARM_MOVT_ABS
                imm4 = (w >> 16) & 0xF
                imm12 = w & 0xFFF
                A = (imm4 << 12) | imm12
                if A & 0x8000: A -= 0x10000
                val = ((S + A) >> 16) & 0xFFFF
                w = (w & 0xFFF0F000) | (((val >> 12) & 0xF) << 16) | (val & 0xFFF)
                struct.pack_into("<I", blob, b_off, w)
            elif r_type == 40:
                pass
            else:
                raise RuntimeError(f"Unsupported ARM reloc type {r_type} for {sym['name']} @ 0x{P:x}")

    exports = {s["name"]: s["va"] for s in syms if s["name"] and s["va"] is not None}
    return bytes(blobs[1]), bytes(blobs[2]), bytes(blobs[3]), exports, exec_ranges


def main():
    parser = argparse.ArgumentParser(
        description="Build AKASO V50 Pro Open CinemaRAW v10 (TJT12052018_CA) from stock V6_181205 SPHOST.BRN."
    )
    parser.add_argument(
        "--stock-brn",
        default=DEFAULT_STOCK_BRN,
        help="Path to stock TJT12052018_V6 SPHOST.BRN (not redistributed in this repo).",
    )
    parser.add_argument(
        "--out-dir",
        default=DEFAULT_OUT_DIR,
        help=f"Output build directory (default: {DEFAULT_OUT_DIR}).",
    )
    args = parser.parse_args()

    stock_brn = args.stock_brn
    out_dir = args.out_dir
    obj_o = os.path.join(out_dir, "cinema_raw.o")
    out_brn = os.path.join(out_dir, "SPHOST.BRN")

    if not os.path.isfile(stock_brn):
        print(
            f"Error: Stock V6 firmware not found at {stock_brn!r}.\n"
            f"Supply your own official AKASO V50 Pro TJT12052018_V6 SPHOST.BRN via:\n"
            f"  python3 tools/build_cinema_raw.py --stock-brn /path/to/SPHOST.BRN",
            file=sys.stderr,
        )
        sys.exit(1)

    os.makedirs(out_dir, exist_ok=True)
    cmd = [
        "clang", "--target=armv7a-none-eabi", "-marm", "-mcpu=cortex-a7",
        "-mfloat-abi=soft", "-mfpu=none", "-mno-unaligned-access",
        "-Oz", "-ffreestanding", "-fno-pic", "-fno-builtin", "-fno-stack-protector",
        "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
        "-Wall", "-Wextra", "-Wno-unused-parameter",
        "-c", SRC_C, "-o", obj_o,
    ]
    print("Compiling:", " ".join(cmd))
    subprocess.run(cmd, check=True)

    shutter_tramp_va = VA_CAVE1_START
    shutter_tramp_sz = 7 * 4
    key_tramp_va = shutter_tramp_va + shutter_tramp_sz
    key_tramp_sz = 10 * 4
    code1_va = key_tramp_va + key_tramp_sz

    blob1, blob2, blob3, exports, exec_ranges = link_elf32_arm_tri(obj_o, code1_va, VA_CAVE2_START, VA_CAVE3_START)
    va_on_shutter = exports["cinema_on_shutter"]
    va_on_frame   = exports["cinema_on_raw_frame"]
    va_on_key     = exports["cinema_on_key"]
    va_on_osd     = exports["cinema_on_osd_draw"]
    va_on_rec_osd = exports["cinema_on_h265_rec_osd"]

    used1 = (code1_va + len(blob1)) - VA_CAVE1_START
    cap1  = VA_CAVE1_END - VA_CAVE1_START
    used2 = len(blob2)
    cap2  = VA_CAVE2_END - VA_CAVE2_START
    used3 = len(blob3)
    cap3  = VA_CAVE3_END - VA_CAVE3_START

    print(f"Linked cinema_raw.o:")
    print(f"  Cave 1 (core) : {used1} / {cap1} B ({100.0*used1/cap1:.1f}%) @ 0x{VA_CAVE1_START:08x}")
    print(f"  Cave 2 (.dng) : {used2} / {cap2} B ({100.0*used2/cap2:.1f}%) @ 0x{VA_CAVE2_START:08x}")
    print(f"  Cave 3 (.sdio): {used3} / {cap3} B ({100.0*used3/cap3:.1f}%) @ 0x{VA_CAVE3_START:08x}")
    print(f"  cinema_on_key       @ 0x{va_on_key:08x}")
    print(f"  cinema_on_shutter   @ 0x{va_on_shutter:08x}")
    print(f"  cinema_on_raw_frame @ 0x{va_on_frame:08x}")
    print(f"  cinema_on_osd_draw  @ 0x{va_on_osd:08x}")
    assert used1 <= cap1, f"Cave 1 overflow! {used1} > {cap1}"
    assert used2 <= cap2, f"Cave 2 overflow! {used2} > {cap2}"
    assert used3 <= cap3, f"Cave 3 overflow! {used3} > {cap3}"

    shutter_tramp_insns = [
        enc_b(shutter_tramp_va + 0, va_on_shutter, link=True),
        enc_cmp_imm(0, 0),
        enc_b(shutter_tramp_va + 8, VA_VIDEOPV_EPILOGUE, link=False, cond=0x1),
        enc_movw(0, 0x202),
        enc_mov_imm(1, 0x0F, rot=10),
        enc_mov_imm(2, 0),
        enc_b(shutter_tramp_va + 24, VA_VIDEOREC_CONT, link=False),
    ]
    shutter_tramp_blob = b"".join(struct.pack("<I", w) for w in shutter_tramp_insns)

    key_tramp_insns = [
        enc_cmp_imm(4, 0),
        enc_b(key_tramp_va + 4, key_tramp_va + 24, link=False, cond=0x1),
        enc_mov_reg(0, 5),
        enc_b(key_tramp_va + 12, va_on_key, link=True),
        enc_cmp_imm(0, 0),
        enc_b(key_tramp_va + 20, VA_VIDEOPV_EPILOGUE, link=False, cond=0x1),
        enc_movw(3, 0x1036),
        enc_movt(3, 0xF100),
        enc_cmp_reg(5, 3),
        enc_b(key_tramp_va + 36, VA_HOOK_KEY_CONT, link=False),
    ]
    key_tramp_blob = b"".join(struct.pack("<I", w) for w in key_tramp_insns)

    brn = bytearray(open(stock_brn, "rb").read())
    orig_len = len(brn)
    off3, = struct.unpack_from("<I", brn, 20 + 2 * 4)
    assert off3 == 0x612120

    def va_to_brn(va):
        return off3 + (va - BASE)

    assert brn[va_to_brn(VA_VERSION_STR):va_to_brn(VA_VERSION_STR) + 15] == b"TJT12052018_V6\x00"
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_KEY))[0] == enc_cmp_reg(5, 3)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_SHUTTER))[0] == 0xE3000202
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_FRAME))[0] == enc_b(VA_HOOK_FRAME, 0x405C238C, link=True)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SKIP_STOCK_TP))[0] == enc_b(VA_SKIP_STOCK_TP, 0x40041DB8, link=True)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_OSD))[0] == enc_b(VA_HOOK_OSD, 0x400159F4, link=False)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_REC_OSD))[0] == 0xE3500000  # cmp r0, #0
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_CAP_1))[0] == enc_movw(0, 0x6440, cond=0x0)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_CAP_2))[0] == enc_movw(3, 0x6480, cond=0xE)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_CAP_3))[0] == 0x03A00B19
    stock_br_h265 = bytes([60, 50, 40, 60, 55, 50, 22, 18, 16, 16, 12, 10, 16, 12, 10, 16, 12, 10])
    stock_br_h264 = bytes([60, 50, 40, 60, 55, 50, 22, 18, 16, 16, 18, 16, 16, 12, 10, 12, 8, 6])
    assert brn[va_to_brn(VA_BR_H265_TBL):va_to_brn(VA_BR_H265_TBL) + 18] == stock_br_h265
    assert brn[va_to_brn(VA_BR_H264_TBL):va_to_brn(VA_BR_H264_TBL) + 18] == stock_br_h264

    brn[va_to_brn(VA_VERSION_STR):va_to_brn(VA_VERSION_STR) + 15] = BUILD_VER
    # V50-safe boosted H.265+ (60 Mbps 4K30 = 2x stock / 36 Mbps 1080P30 = 4.5x stock)
    # & H.264+ (75 Mbps 4K30 / 36 Mbps 1080P30) within HEVC Level 5.1/5.2 FIFO limits
    brn[va_to_brn(VA_BR_H265_TBL):va_to_brn(VA_BR_H265_TBL) + 18] = bytes([
        120, 100, 80,   100, 90, 80,    84, 72, 60,     72, 60, 48,    72, 60, 48,    60, 48, 36
    ])
    brn[va_to_brn(VA_BR_H264_TBL):va_to_brn(VA_BR_H264_TBL) + 18] = bytes([
         75,  65, 55,    70, 60, 50,    48, 40, 32,     36, 30, 24,    36, 30, 24,    30, 24, 18
    ])
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_KEY), enc_b(VA_HOOK_KEY, key_tramp_va, link=False))
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_SHUTTER), enc_b(VA_HOOK_SHUTTER, shutter_tramp_va, link=False))
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_FRAME), enc_b(VA_HOOK_FRAME, va_on_frame, link=True))
    struct.pack_into("<I", brn, va_to_brn(VA_SKIP_STOCK_TP), 0xE1A00000)
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_OSD), enc_b(VA_HOOK_OSD, va_on_osd, link=False))
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_REC_OSD), enc_b(VA_HOOK_REC_OSD, va_on_rec_osd, link=False))
    struct.pack_into("<I", brn, va_to_brn(VA_SD_CAP_1), enc_movw(0, 0xD0C0, cond=0x0))
    struct.pack_into("<I", brn, va_to_brn(VA_SD_CAP_2), enc_movw(3, 0xD0C0, cond=0xE))
    struct.pack_into("<I", brn, va_to_brn(VA_SD_CAP_3), enc_movw(0, 0xD0C0, cond=0x0))

    full_cave1 = shutter_tramp_blob + key_tramp_blob + blob1
    brn[va_to_brn(VA_CAVE1_START):va_to_brn(VA_CAVE1_START) + len(full_cave1)] = full_cave1
    brn[va_to_brn(VA_CAVE2_START):va_to_brn(VA_CAVE2_START) + len(blob2)] = blob2
    brn[va_to_brn(VA_CAVE3_START):va_to_brn(VA_CAVE3_START) + len(blob3)] = blob3

    struct.pack_into("<I", brn, 0x1FC, 0)
    partial_sum = sum(struct.unpack_from(f"<{len(brn) // 4}I", brn, 0)) & 0xFFFFFFFF
    new_chk = (-partial_sum) & 0xFFFFFFFF
    struct.pack_into("<I", brn, 0x1FC, new_chk)

    assert len(brn) == orig_len
    final_sum = sum(struct.unpack_from(f"<{len(brn) // 4}I", brn, 0)) & 0xFFFFFFFF
    assert final_sum == 0

    with open(out_brn, "wb") as f:
        f.write(brn)

    # Mandatory ISA safety check: 0 NEON/VFP across ALL executable code in ALL 3 caves!
    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
    neon_hits = []
    cave_map = {1: (code1_va, blob1), 2: (VA_CAVE2_START, blob2), 3: (VA_CAVE3_START, blob3)}
    check_slices = [(VA_CAVE1_START, shutter_tramp_blob + key_tramp_blob)]
    for cid, sva, ssz in exec_ranges:
        cbase, cbuf = cave_map[cid]
        off = sva - cbase
        check_slices.append((sva, cbuf[off:off + ssz]))
    for base_va, buf in check_slices:
        for i in range(0, len(buf), 4):
            insns = list(md.disasm(buf[i:i+4], base_va + i))
            if insns and insns[0].mnemonic.startswith("v"):
                neon_hits.append(f"0x{insns[0].address:08x}: {insns[0].mnemonic} {insns[0].op_str}")
    assert not neon_hits, f"NEON/VFP instructions found in executable code! {neon_hits}"

    print(f"\nBuilt {out_brn} ({len(brn)} bytes)")
    print(f"  Version         : {BUILD_VER.decode().rstrip(chr(0))}")
    print(f"  Checksum @ 0x1FC: 0x{new_chk:08x} (whole-file u32 sum = 0x{final_sum:08x})")
    print(f"  ISA safety check: 0 NEON/VFP instructions across ALL 3 caves (PASS)")


if __name__ == "__main__":
    main()
