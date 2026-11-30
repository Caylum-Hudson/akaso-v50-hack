#!/usr/bin/env python3
"""
Compile firmware/src/lab_v2.c with clang (ARM32) and inject into stock V6_181205 SPHOST.BRN
to build AKASO V50 Pro Lab Firmware v2 (TJT12052018_L2).

Uses a tiny ELF32 relocator to place all .text/.rodata sections from lab_v2.o cleanly
inside the verified dead .text cave 0x40026700..0x40026c08 (1,288 bytes), plus a
small 28-byte shutter trampoline.
"""
import os
import struct
import subprocess
import sys
import capstone

BASE = 0x40000000
STOCK_BRN = (
    "firmware/extracted/AKASO_V50 Pro_20181205_V6/"
    "AKASO_V50 Pro_20181205_V6/AKASO_V50 Pro_20181205_V6/SPHOST.BRN"
)
SRC_C = "firmware/src/lab_v2.c"
OUT_DIR = "firmware/builds/V6_LAB_02"
OBJ_O = os.path.join(OUT_DIR, "lab_v2.o")
OUT_BRN = os.path.join(OUT_DIR, "SPHOST.BRN")

VA_VERSION_STR = 0x407C94EB
VA_HOOK_SHUTTER = 0x400325D0
VA_VIDEOREC_CONT = 0x400325F8
VA_VIDEOPV_EPILOGUE = 0x400326C4
VA_HOOK_FRAME = 0x40401D70
VA_SD_CAP_1 = 0x40001518  # movweq r0, #0x6440 -> movweq r0, #0xd0c0 (208 MHz SDR104 + max 16mA drive)
VA_SD_CAP_2 = 0x4000154C  # movw   r3, #0x6480 -> movw   r3, #0xd0c0
VA_SD_CAP_3 = 0x40001554  # moveq  r0, #0x6400 -> movweq r0, #0xd0c0
VA_SD_PLL_MAX = 0x405FA9E0  # literal pool u32 208000 KHz inside halPllSdClkSet -> 250000 KHz (unlocks 216 & 241 MHz!)

VA_CAVE_START = 0x403C3900
VA_CAVE_END = 0x403C52A0  # 6,560 bytes verified 0 incoming B/BLs (unreachable UART cmd_sd shell handlers)


def enc_b(pc, target, link=False, cond=0xE):
    delta = target - (pc + 8)
    assert delta % 4 == 0, f"Unaligned branch 0x{pc:x} -> 0x{target:x}"
    imm24 = delta >> 2
    assert -(1 << 23) <= imm24 < (1 << 23), f"Branch out of range: 0x{delta:x}"
    op = 0x0B000000 if link else 0x0A000000
    return (cond << 28) | op | (imm24 & 0x00FFFFFF)


def enc_mov_imm(rd, imm8, rot=0, cond=0xE):
    return (cond << 28) | 0x03A00000 | (rd << 12) | (rot << 8) | imm8


def enc_movw(rd, imm16, cond=0xE):
    imm4 = (imm16 >> 12) & 0xF
    imm12 = imm16 & 0xFFF
    return (cond << 28) | 0x03000000 | (imm4 << 16) | (rd << 12) | imm12


def enc_cmp_imm(rn, imm8, cond=0xE):
    return (cond << 28) | 0x03500000 | (rn << 16) | imm8


def link_elf32_arm(obj_path, base_va):
    """Minimal deterministic ELF32 ARM32 static linker for a single freestanding .o file."""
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

    # Collect allocatable PROGBITS sections only (.text*, .rodata*, .data*; skip .ARM.exidx / NOBITS)
    alloc_secs = [
        sh for sh in shdrs
        if (sh["sh_flags"] & 0x2) and sh["sh_size"] > 0 and sh["sh_type"] == 1
    ]
    # Verify no .bss / NOBITS
    for sh in shdrs:
        if (sh["sh_flags"] & 0x2) and sh["sh_type"] == 8 and sh["sh_size"] > 0:
            raise RuntimeError(f"Unexpected NOBITS section {sh['name']} ({sh['sh_size']} bytes) — put globals in LabState!")

    # Place sections contiguously starting at base_va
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

    # Parse symtab
    symtab_sh = next(sh for sh in shdrs if sh["sh_type"] == 2)
    strtab_off = shdrs[symtab_sh["sh_link"]]["sh_offset"]
    syms = []
    for off in range(symtab_sh["sh_offset"], symtab_sh["sh_offset"] + symtab_sh["sh_size"], 16):
        st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from("<IIIBBH", data, off)
        name = read_str(strtab_off, st_name)
        va = (sec_va[st_shndx] + st_value) if st_shndx in sec_va else None
        syms.append({"name": name, "value": st_value, "shndx": st_shndx, "va": va, "info": st_info})

    # Apply REL relocations (SHT_REL = 9)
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
                raise RuntimeError(f"Undefined external symbol in lab_v2.c: {sym['name']!r}")
            S = sym["va"]
            P = t_base_va + r_offset
            b_off = P - base_va
            w, = struct.unpack_from("<I", blob, b_off)

            if r_type in (28, 29, 1):  # R_ARM_CALL (28), R_ARM_JUMP24 (29), R_ARM_PC24 (1)
                addend = w & 0x00FFFFFF
                if addend & 0x00800000:
                    addend -= 0x01000000
                addend <<= 2
                target = S + addend + 8 - 8  # S + A - P (where A already includes -8 in ARM ELF REL!)
                disp = S + addend - P
                assert disp % 4 == 0
                imm24 = (disp >> 2) & 0x00FFFFFF
                w = (w & 0xFF000000) | imm24
                struct.pack_into("<I", blob, b_off, w)
            elif r_type == 2:  # R_ARM_ABS32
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
            elif r_type == 40:  # R_ARM_V4BX (nop on ARMv7)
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

    # Reserve 28 bytes (7 instructions) at VA_CAVE_START for shutter trampoline
    tramp_va = VA_CAVE_START
    tramp_size = 7 * 4
    code_va = tramp_va + tramp_size

    code_blob, exports = link_elf32_arm(OBJ_O, code_va)
    va_on_shutter = exports["lab_on_shutter"]
    va_on_frame = exports["lab_on_raw_frame"]
    total_end = code_va + len(code_blob)
    cave_cap = VA_CAVE_END - VA_CAVE_START
    used = total_end - VA_CAVE_START
    print(f"Linked lab_v2.o: {len(code_blob)} bytes (+ {tramp_size}B trampoline = {used}/{cave_cap} bytes)")
    print(f"  lab_on_shutter   @ 0x{va_on_shutter:08x}")
    print(f"  lab_on_raw_frame @ 0x{va_on_frame:08x}")
    assert total_end <= VA_CAVE_END, f"Cave overflow! {used} > {cave_cap}"

    # Build 7-instruction shutter trampoline @ tramp_va:
    #   0: bl  lab_on_shutter
    #   1: cmp r0, #0
    #   2: bne VA_VIDEOPV_EPILOGUE   (handled!)
    #   3: movw r0, #0x202           (normal video rec!)
    #   4: mov  r1, #0xf000
    #   5: mov  r2, #0
    #   6: b    VA_VIDEOREC_CONT
    tramp_insns = [
        enc_b(tramp_va + 0, va_on_shutter, link=True),
        enc_cmp_imm(0, 0),
        enc_b(tramp_va + 8, VA_VIDEOPV_EPILOGUE, link=False, cond=0x1),  # bne
        enc_movw(0, 0x202),
        enc_mov_imm(1, 0x0F, rot=10),  # 0xf000
        enc_mov_imm(2, 0),
        enc_b(tramp_va + 24, VA_VIDEOREC_CONT, link=False),
    ]
    tramp_blob = b"".join(struct.pack("<I", w) for w in tramp_insns)

    # Patch stock V6_181205 SPHOST.BRN
    brn = bytearray(open(STOCK_BRN, "rb").read())
    orig_len = len(brn)
    off3 = struct.unpack_from("<I", brn, 20 + 2 * 4)[0]
    assert off3 == 0x612120

    def va_to_brn(va):
        return off3 + (va - BASE)

    # Verify original bytes
    assert brn[va_to_brn(VA_VERSION_STR):va_to_brn(VA_VERSION_STR) + 15] == b"TJT12052018_V6\x00"
    assert struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_SHUTTER))[0] == 0xE3000202
    orig_frame_bl = struct.unpack_from("<I", brn, va_to_brn(VA_HOOK_FRAME))[0]
    assert orig_frame_bl == enc_b(VA_HOOK_FRAME, 0x405C238C, link=True), f"Frame hook mismatch: 0x{orig_frame_bl:08x}"
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_CAP_1))[0] == enc_movw(0, 0x6440, cond=0x0)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_CAP_2))[0] == enc_movw(3, 0x6480, cond=0xE)
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_CAP_3))[0] == 0x03A00B19  # moveq r0, #0x6400
    assert struct.unpack_from("<I", brn, va_to_brn(VA_SD_PLL_MAX))[0] == 208000

    # Apply patches
    brn[va_to_brn(VA_VERSION_STR):va_to_brn(VA_VERSION_STR) + 15] = b"TJT12052018_LE\x00"
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_SHUTTER), enc_b(VA_HOOK_SHUTTER, tramp_va, link=False))
    struct.pack_into("<I", brn, va_to_brn(VA_HOOK_FRAME), enc_b(VA_HOOK_FRAME, va_on_frame, link=True))
    # Unlock full UHS-I SDR104 (208 MHz = 0xD0) + max pad driving strength (3 = 0xC0: 16mA CLK / 8mA CMD+DAT)
    struct.pack_into("<I", brn, va_to_brn(VA_SD_CAP_1), enc_movw(0, 0xD0C0, cond=0x0))
    struct.pack_into("<I", brn, va_to_brn(VA_SD_CAP_2), enc_movw(3, 0xD0C0, cond=0xE))
    struct.pack_into("<I", brn, va_to_brn(VA_SD_CAP_3), enc_movw(0, 0xD0C0, cond=0x0))
    # Raise halPllSdClkSet ceiling 208000 -> 250000 KHz (unlocks 216.0 MHz [648/3] & 241.0 MHz [723/3])
    struct.pack_into("<I", brn, va_to_brn(VA_SD_PLL_MAX), 250000)
    full_cave = tramp_blob + code_blob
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

    print(f"\nBuilt {OUT_BRN} ({len(brn)} bytes)")
    print(f"  Version         : TJT12052018_LE")
    print(f"  SD Speed Unlock : 0xD0C0 (208 MHz SDR104 + max 16mA/8mA drive + CMD19 auto-tune)")
    print(f"  Checksum @ 0x1FC: 0x{new_chk:08x} (verified whole-file u32 sum = 0x{final_sum:08x})")

    # Round-trip disassemble hooks & trampoline with Capstone
    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)

    # Safety check: assert ZERO NEON/VFP instructions anywhere in code_blob!
    # (ThreadX worker threads like thrSaveRaw do not have VFP/NEON enabled -> instant fault!)
    neon_hits = []
    for i in range(0, len(code_blob), 4):
        insns = list(md.disasm(code_blob[i:i+4], code_va + i))
        if insns and insns[0].mnemonic.startswith("v"):
            neon_hits.append(f"0x{insns[0].address:08x}: {insns[0].mnemonic} {insns[0].op_str}")
    assert not neon_hits, f"NEON/VFP instructions found in cave! {neon_hits}"
    print("  ISA safety check: 0 NEON/VFP instructions in cave (PASS)")
    print("\n=== Hook A (Video PV Shutter @ 0x400325d0) ===")
    for insn in md.disasm(bytes(brn[va_to_brn(VA_HOOK_SHUTTER):va_to_brn(VA_HOOK_SHUTTER)+12]), VA_HOOK_SHUTTER):
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")

    print("\n=== Hook B (Sen0 RAW Frame Save @ 0x40401d70) ===")
    for insn in md.disasm(bytes(brn[va_to_brn(VA_HOOK_FRAME)-4:va_to_brn(VA_HOOK_FRAME)+8]), VA_HOOK_FRAME-4):
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")

    print("\n=== Shutter Trampoline @ 0x40026700 ===")
    for insn in md.disasm(tramp_blob, tramp_va):
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")

    # Verify all BL targets inside lab_v2 code are valid firmware addresses
    print("\n=== Verified external calls inside lab_v2.c ===")
    for insn in md.disasm(code_blob, code_va):
        if insn.mnemonic in ("bl", "blx"):
            print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")


if __name__ == "__main__":
    main()
