#!/usr/bin/env python3
"""
Compile firmware/src/cinema_raw.c (ARMv7-A soft-float, 0 NEON/VFP) and inject into
stock V6_181205 SPHOST.BRN to build AKASO V50 Pro Open CinemaRAW v1 (TJT12052018_C1).

Hooks installed:
  1. SDIO 198 MHz SDR104 unlock   : 0x40001518, 0x4000154C, 0x40001554 -> 0xD0C0
  2. Hook K (Physical Key Handler): 0x4003251C -> key_trampoline -> cinema_on_key
  3. Hook A (Shutter Capture)     : 0x400325D0 -> shutter_trampoline -> cinema_on_shutter
  4. Hook B (RAW Frame Callback)  : 0x40401D70 -> bl cinema_on_raw_frame
  5. Hook C (Cinema HUD Overlay)  : 0x400358CC -> b cinema_on_osd_draw

Code cave: verified 0-xref unreachable UART cmd_sd zone 0x403C3900..0x403C52A0 (6,560 B).
"""
import os
import struct
import subprocess
import capstone

BASE = 0x40000000
STOCK_BRN = (
    "firmware/extracted/AKASO_V50 Pro_20181205_V6/"
    "AKASO_V50 Pro_20181205_V6/AKASO_V50 Pro_20181205_V6/SPHOST.BRN"
)
SRC_C = "firmware/src/cinema_raw.c"
OUT_DIR = "firmware/builds/V6_CINEMA_02"
OBJ_O = os.path.join(OUT_DIR, "cinema_raw.o")
OUT_BRN = os.path.join(OUT_DIR, "SPHOST.BRN")
BUILD_VER = b"TJT12052018_C2\x00"

VA_VERSION_STR      = 0x407C94EB
VA_HOOK_KEY         = 0x4003251C  # cmp r5, r3 inside appVideoViewKeyHandler
VA_HOOK_KEY_CONT    = 0x40032520  # beq #0x400325dc
VA_HOOK_SHUTTER     = 0x400325D0  # movw r0, #0x202
VA_VIDEOREC_CONT    = 0x400325F8
VA_VIDEOPV_EPILOGUE = 0x400326C4
VA_HOOK_FRAME       = 0x40401D70  # bl fsSimpleWrite (0x405C238C)
VA_SKIP_STOCK_TP    = 0x400358B8  # bl 0x40041db8 (stock arrows + old touchboxes -> NOP)
VA_HOOK_OSD         = 0x400358CC  # b appOsd_GfxRefreshSet (0x400159F4)

VA_SD_CAP_1         = 0x40001518  # movweq r0, #0x6440 -> #0xD0C0
VA_SD_CAP_2         = 0x4000154C  # movw   r3, #0x6480 -> #0xD0C0
VA_SD_CAP_3         = 0x40001554  # moveq  r0, #0x6400 -> #0xD0C0

VA_CAVE_START       = 0x403C3900
VA_CAVE_END         = 0x403C52A0  # 6,560 bytes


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


def link_elf32_arm(obj_path, base_va):
    """Deterministic ELF32 ARM32 static linker for a single freestanding .o file."""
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
    blob = bytearray()
    cur_va = base_va
    for sh in alloc_secs:
        align = max(4, sh["sh_addralign"])
        while cur_va % align != 0:
            blob.append(0)
            cur_va += 1
        sec_va[sh["idx"]] = cur_va
        blob.extend(data[sh["sh_offset"]:sh["sh_offset"] + sh["sh_size"]])
        cur_va += sh["sh_size"]
    while len(blob) % 4 != 0:
        blob.append(0)
        cur_va += 1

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
        for off in range(sh["sh_offset"], sh["sh_offset"] + sh["sh_size"], 8):
            r_offset, r_info = struct.unpack_from("<II", data, off)
            r_type = r_info & 0xFF
            r_sym = r_info >> 8
            sym = syms[r_sym]
            if sym["va"] is None:
                raise RuntimeError(f"Undefined external symbol in cinema_raw.c: {sym['name']!r}")
            S = sym["va"]
            P = t_base_va + r_offset
            b_off = P - base_va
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
            elif r_type == 40:  # R_ARM_V4BX
                pass
            else:
                raise RuntimeError(f"Unsupported ARM reloc type {r_type} for {sym['name']} @ 0x{P:x}")

    exports = {s["name"]: s["va"] for s in syms if s["name"] and s["va"] is not None}
    return bytes(blob), exports


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    cmd = [
        "clang", "--target=armv7a-none-eabi", "-marm", "-mcpu=cortex-a7",
        "-mfloat-abi=soft", "-mfpu=none", "-mno-unaligned-access",
        "-Oz", "-ffreestanding", "-fno-pic", "-fno-builtin", "-fno-stack-protector",
        "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
        "-Wall", "-Wextra", "-Wno-unused-parameter",
        "-c", SRC_C, "-o", OBJ_O,
    ]
    print("Compiling:", " ".join(cmd))
    subprocess.run(cmd, check=True)

    # Reserve two trampolines at VA_CAVE_START:
    #   1. shutter_trampoline (7 insns = 28 B)
    #   2. key_trampoline     (10 insns = 40 B)
    shutter_tramp_va = VA_CAVE_START
    shutter_tramp_sz = 7 * 4
    key_tramp_va = shutter_tramp_va + shutter_tramp_sz
    key_tramp_sz = 10 * 4
    code_va = key_tramp_va + key_tramp_sz

    code_blob, exports = link_elf32_arm(OBJ_O, code_va)
    va_on_shutter = exports["cinema_on_shutter"]
    va_on_frame   = exports["cinema_on_raw_frame"]
    va_on_key     = exports["cinema_on_key"]
    va_on_osd     = exports["cinema_on_osd_draw"]

    total_end = code_va + len(code_blob)
    cave_cap = VA_CAVE_END - VA_CAVE_START
    used = total_end - VA_CAVE_START
    print(f"Linked cinema_raw.o: {len(code_blob)} B (+ {shutter_tramp_sz + key_tramp_sz} B trampolines = {used}/{cave_cap} B)")
    print(f"  cinema_on_key       @ 0x{va_on_key:08x}")
    print(f"  cinema_on_shutter   @ 0x{va_on_shutter:08x}")
    print(f"  cinema_on_raw_frame @ 0x{va_on_frame:08x}")
    print(f"  cinema_on_osd_draw  @ 0x{va_on_osd:08x}")
    assert total_end <= VA_CAVE_END, f"Cave overflow! {used} > {cave_cap}"

    # Trampoline 1: Shutter hook @ 0x400325D0
    shutter_tramp_insns = [
        enc_b(shutter_tramp_va + 0, va_on_shutter, link=True),
        enc_cmp_imm(0, 0),
        enc_b(shutter_tramp_va + 8, VA_VIDEOPV_EPILOGUE, link=False, cond=0x1),  # bne handled
        enc_movw(0, 0x202),
        enc_mov_imm(1, 0x0F, rot=10),  # 0xF000
        enc_mov_imm(2, 0),
        enc_b(shutter_tramp_va + 24, VA_VIDEOREC_CONT, link=False),
    ]
    shutter_tramp_blob = b"".join(struct.pack("<I", w) for w in shutter_tramp_insns)

    # Trampoline 2: Key hook @ 0x4003251C (r4 = menu_state, r5 = msg)
    #   0: cmp  r4, #0              ; if stock menu is open, fall through untouched!
    #   1: bne  fallthrough (+24)
    #   2: mov  r0, r5
    #   3: bl   cinema_on_key
    #   4: cmp  r0, #0
    #   5: bne  VA_VIDEOPV_EPILOGUE ; handled!
    # fallthrough (+24):
    #   6: movw r3, #0x1036         ; restore r3 = 0xF1001036
    #   7: movt r3, #0xF100
    #   8: cmp  r5, r3              ; original instruction @ 0x4003251C
    #   9: b    VA_HOOK_KEY_CONT    ; resume at 0x40032520
    key_tramp_insns = [
        enc_cmp_imm(4, 0),
        enc_b(key_tramp_va + 4, key_tramp_va + 24, link=False, cond=0x1),  # bne fallthrough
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

    # Patch stock V6_181205 SPHOST.BRN
    brn = bytearray(open(STOCK_BRN, "rb").read())
    orig_len = len(brn)
    off3, = struct.unpack_from("<I", brn, 20 + 2 * 4)
    assert off3 == 0x612120

    def va_to_brn(va):
        return off3 + (va - BASE)

    # Verify original stock instructions before patching
    assert brn[va_to_brn(VA_VERSION_STR):va_to_brn(VA_VERSION_STR) + 15] == b"TJT12052018_V6\x00"
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_KEY))[0] == enc_cmp_reg(5, 3)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_SHUTTER))[0] == 0xE3000202
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_FRAME))[0] == enc_b(VA_HOOK_FRAME, 0x405C238C, link=True)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SKIP_STOCK_TP))[0] == enc_b(VA_SKIP_STOCK_TP, 0x40041DB8, link=True)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_OSD))[0] == enc_b(VA_HOOK_OSD, 0x400159F4, link=False)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_CAP_1))[0] == enc_movw(0, 0x6440, cond=0x0)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_CAP_2))[0] == enc_movw(3, 0x6480, cond=0xE)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_CAP_3))[0] == 0x03A00B19

    # Apply patches
    brn[va_to_brn(VA_VERSION_STR):va_to_brn(VA_VERSION_STR) + 15] = BUILD_VER
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_KEY), enc_b(VA_HOOK_KEY, key_tramp_va, link=False))
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_SHUTTER), enc_b(VA_HOOK_SHUTTER, shutter_tramp_va, link=False))
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_FRAME), enc_b(VA_HOOK_FRAME, va_on_frame, link=True))
    struct.pack_into("<I", brn, va_to_brn(VA_SKIP_STOCK_TP), 0xE1A00000)  # NOP out stock preview arrows/touchboxes
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_OSD), enc_b(VA_HOOK_OSD, va_on_osd, link=False))

    # Unlock UHS-I SDR104 198 MHz + max pad drive (stock PLL ceiling 208000 KHz kept intact!)
    struct.pack_into("<I", brn, va_to_brn(VA_SD_CAP_1), enc_movw(0, 0xD0C0, cond=0x0))
    struct.pack_into("<I", brn, va_to_brn(VA_SD_CAP_2), enc_movw(3, 0xD0C0, cond=0xE))
    struct.pack_into("<I", brn, va_to_brn(VA_SD_CAP_3), enc_movw(0, 0xD0C0, cond=0x0))

    full_cave = shutter_tramp_blob + key_tramp_blob + code_blob
    brn[va_to_brn(VA_CAVE_START):va_to_brn(VA_CAVE_START) + len(full_cave)] = full_cave

    # Recompute exact zero-sum checksum at 0x1FC
    struct.pack_into("<I", brn, 0x1FC, 0)
    partial_sum = sum(struct.unpack_from(f"<{len(brn) // 4}I", brn, 0)) & 0xFFFFFFFF
    new_chk = (-partial_sum) & 0xFFFFFFFF
    struct.pack_into("<I", brn, 0x1FC, new_chk)

    assert len(brn) == orig_len
    final_sum = sum(struct.unpack_from(f"<{len(brn) // 4}I", brn, 0)) & 0xFFFFFFFF
    assert final_sum == 0

    with open(OUT_BRN, "wb") as f:
        f.write(brn)

    # Mandatory ISA safety check: 0 NEON/VFP instructions anywhere in cave!
    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
    neon_hits = []
    for i in range(0, len(full_cave), 4):
        insns = list(md.disasm(full_cave[i:i+4], VA_CAVE_START + i))
        if insns and insns[0].mnemonic.startswith("v"):
            neon_hits.append(f"0x{insns[0].address:08x}: {insns[0].mnemonic} {insns[0].op_str}")
    assert not neon_hits, f"NEON/VFP instructions found in cave! {neon_hits}"

    print(f"\nBuilt {OUT_BRN} ({len(brn)} bytes)")
    print(f"  Version         : {BUILD_VER.decode().rstrip(chr(0))}")
    print(f"  Cave Usage      : {used} / {cave_cap} bytes ({100.0*used/cave_cap:.1f}%)")
    print(f"  Checksum @ 0x1FC: 0x{new_chk:08x} (whole-file u32 sum = 0x{final_sum:08x})")
    print(f"  ISA safety check: 0 NEON/VFP instructions in cave (PASS)")

    print("\n=== Hook K (Key Handler @ 0x4003251C) ===")
    for insn in md.disasm(bytes(brn[va_to_brn(VA_HOOK_KEY)-4:va_to_brn(VA_HOOK_KEY)+8]), VA_HOOK_KEY-4):
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")

    print("\n=== Key Trampoline ===")
    for insn in md.disasm(key_tramp_blob, key_tramp_va):
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")

    print("\n=== Hook A (Shutter @ 0x400325D0) ===")
    for insn in md.disasm(bytes(brn[va_to_brn(VA_HOOK_SHUTTER):va_to_brn(VA_HOOK_SHUTTER)+8]), VA_HOOK_SHUTTER):
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")

    print("\n=== Hook B (RAW Frame @ 0x40401D70) ===")
    for insn in md.disasm(bytes(brn[va_to_brn(VA_HOOK_FRAME):va_to_brn(VA_HOOK_FRAME)+8]), VA_HOOK_FRAME):
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")

    print("\n=== Hook C (Cinema HUD @ 0x400358CC) ===")
    for insn in md.disasm(bytes(brn[va_to_brn(VA_HOOK_OSD)-4:va_to_brn(VA_HOOK_OSD)+4]), VA_HOOK_OSD-4):
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")


if __name__ == "__main__":
    main()
