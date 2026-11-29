#!/usr/bin/env python3
"""
Build AKASO V50 Pro V6 Lab Firmware v1 (TJT12052018_L1) from stock TJT12052018_V6.

Patches applied to offset3 (ARM32, loaded at 0x40000000):
  1. Version string at 0x407c94eb: "TJT12052018_V6" -> "TJT12052018_L1"
  2. Video PV Shutter hook at 0x400325d0: B 0x40026a4c (dead appTbBat_CurveState .text cave)
     - If D:\\LABCAP.TXT does NOT exist: executes original Video Rec transition (0x202).
     - If D:\\LABCAP.TXT DOES exist:
         * Closes D:\\LABCAP.TXT
         * Writes D:\\LAB_META.TXT with build ID & mode metadata
         * Forces pvraw disk = 'D' (0x408c722c)
         * Calls cmdPrvRaw(3, {"2", "1", "1"}) @ 0x404013c8 -> captures live-view Bayer RAW
           frame (D:\\Sen0-00000.RAW, incrementing on each Shutter press)
         * Returns cleanly to Video Preview epilogue (0x400326c4)
  3. Recomputes SPHOST.BRN header checksum at offset 0x1FC so sum_u32_le(file) == 0x00000000.
"""
import os
import struct
import sys
import capstone

BASE = 0x40000000
STOCK_BRN = (
    "firmware/extracted/AKASO_V50 Pro_20181205_V6/"
    "AKASO_V50 Pro_20181205_V6/AKASO_V50 Pro_20181205_V6/SPHOST.BRN"
)
OUT_DIR = "firmware/builds/V6_LAB_01"
OUT_BRN = os.path.join(OUT_DIR, "SPHOST.BRN")

# Verified V6_181205 addresses (VA)
VA_VERSION_STR = 0x407C94EB
VA_HOOK_SITE = 0x400325D0
VA_VIDEOREC_CONT = 0x400325F8
VA_VIDEOPV_EPILOGUE = 0x400326C4
VA_CAVE = 0x40026A4C
VA_CAVE_LIMIT = 0x40026BE0  # conservative end before literal pool

VA_FS_OPEN = 0x405C1FB0
VA_FS_CLOSE = 0x405C1F38
VA_WRITE_FILE = 0x4000E6B0
VA_CMD_PVRAW = 0x404013C8
VA_PVRAW_DISK = 0x408C722C


# --- Minimal exact ARM32 instruction encoders ---
def enc_b(pc, target, link=False, cond=0xE):
    delta = target - (pc + 8)
    assert delta % 4 == 0, f"Unaligned branch target 0x{target:x}"
    imm24 = delta >> 2
    assert -(1 << 23) <= imm24 < (1 << 23), f"Branch out of range: 0x{delta:x}"
    op = 0x0B000000 if link else 0x0A000000
    return (cond << 28) | op | (imm24 & 0x00FFFFFF)


def enc_ldr_pc(rd, pc, pool_va, cond=0xE):
    delta = pool_va - (pc + 8)
    u = 1 if delta >= 0 else 0
    imm12 = abs(delta)
    assert imm12 < 0x1000, f"LDR literal pool out of range: {delta}"
    return (cond << 28) | 0x051F0000 | (u << 23) | (rd << 12) | imm12


def enc_mov_imm(rd, imm8, rot=0, cond=0xE):
    assert 0 <= imm8 <= 0xFF and 0 <= rot <= 15
    return (cond << 28) | 0x03A00000 | (rd << 12) | (rot << 8) | imm8


def enc_movw(rd, imm16, cond=0xE):
    assert 0 <= imm16 <= 0xFFFF
    imm4 = (imm16 >> 12) & 0xF
    imm12 = imm16 & 0xFFF
    return (cond << 28) | 0x03000000 | (imm4 << 16) | (rd << 12) | imm12


def enc_cmp_imm(rn, imm8, cond=0xE):
    return (cond << 28) | 0x03500000 | (rn << 16) | imm8


def enc_strb(rt, rn, imm12=0, cond=0xE):
    return (cond << 28) | 0x05C00000 | (rn << 16) | (rt << 12) | (imm12 & 0xFFF)


def assemble_cave_clean(cave_va):
    meta_body = b"BUILD=TJT12052018_L1\r\nMODE=PVRAW_SINGLE_1\r\n"
    num_insns = 21
    code_size = num_insns * 4
    pool_va = cave_va + code_size
    pool_size = 5 * 4
    argv_va = pool_va + pool_size
    argv_size = 3 * 4

    str_va = argv_va + argv_size
    s_labcap = b"D:\\LABCAP.TXT\x00"
    s_meta_path = b"D:\\LAB_META.TXT\x00"
    s_meta_body = meta_body + b"\x00"
    s_2 = b"2\x00"
    s_1 = b"1\x00"

    va_labcap = str_va
    va_meta_path = va_labcap + len(s_labcap)
    va_meta_body = va_meta_path + len(s_meta_path)
    va_s2 = va_meta_body + len(s_meta_body)
    va_s1 = va_s2 + len(s_2)
    end_va = (va_s1 + len(s_1) + 3) & ~3
    assert end_va <= VA_CAVE_LIMIT, f"Cave overflow: 0x{end_va:x} > 0x{VA_CAVE_LIMIT:x}"

    va_normal = cave_va + 17 * 4
    insns = []

    def emit(w):
        insns.append(w)

    def pc():
        return cave_va + len(insns) * 4

    # 0..4: Check D:\LABCAP.TXT
    emit(enc_ldr_pc(0, pc(), pool_va + 0))                 # 0: ldr r0, ="D:\\LABCAP.TXT"
    emit(enc_mov_imm(1, 0x10))                             # 1: mov r1, #0x10
    emit(enc_b(pc(), VA_FS_OPEN, link=True))               # 2: bl sp5kFsFileOpen
    emit(enc_cmp_imm(0, 0))                                # 3: cmp r0, #0
    emit(enc_b(pc(), va_normal, link=False, cond=0x0))     # 4: beq normal_video_rec

    # 5: Close handle
    emit(enc_b(pc(), VA_FS_CLOSE, link=True))              # 5: bl sp5kFsFileClose

    # 6..9: Write D:\LAB_META.TXT
    emit(enc_ldr_pc(0, pc(), pool_va + 4))                 # 6: ldr r0, ="D:\\LAB_META.TXT"
    emit(enc_ldr_pc(1, pc(), pool_va + 8))                 # 7: ldr r1, =meta_body
    emit(enc_mov_imm(2, len(meta_body)))                   # 8: mov r2, #43
    emit(enc_b(pc(), VA_WRITE_FILE, link=True))            # 9: bl WriteFile

    # 10..12: Ensure pvraw disk = 'D'
    emit(enc_ldr_pc(3, pc(), pool_va + 12))                # 10: ldr r3, =0x408c722c
    emit(enc_mov_imm(2, ord("D")))                         # 11: mov r2, #'D'
    emit(enc_strb(2, 3, 0))                                # 12: strb r2, [r3]

    # 13..16: Call cmdPrvRaw(3, {"2", "1", "1"}) and return to Video PV epilogue
    emit(enc_mov_imm(0, 3))                                # 13: mov r0, #3
    emit(enc_ldr_pc(1, pc(), pool_va + 16))                # 14: ldr r1, =argv_pvraw
    emit(enc_b(pc(), VA_CMD_PVRAW, link=True))             # 15: bl cmdPrvRaw
    emit(enc_b(pc(), VA_VIDEOPV_EPILOGUE, link=False))     # 16: b 0x400326c4

    # 17..20: normal_video_rec fallback
    assert pc() == va_normal
    emit(enc_movw(0, 0x202))                               # 17: movw r0, #0x202
    emit(enc_mov_imm(1, 0x0F, rot=10))                     # 18: mov r1, #0xf000 (0x0f ROR 20 == 0xf000)
    emit(enc_mov_imm(2, 0))                                # 19: mov r2, #0
    emit(enc_b(pc(), VA_VIDEOREC_CONT, link=False))        # 20: b 0x400325f8

    assert len(insns) == num_insns

    blob = bytearray()
    for w in insns:
        blob.extend(struct.pack("<I", w))
    # Literal pool
    for w in (va_labcap, va_meta_path, va_meta_body, VA_PVRAW_DISK, argv_va):
        blob.extend(struct.pack("<I", w))
    # argv_pvraw
    for w in (va_s2, va_s1, va_s1):
        blob.extend(struct.pack("<I", w))
    # Strings
    blob.extend(s_labcap + s_meta_path + s_meta_body + s_2 + s_1)
    while len(blob) % 4:
        blob.append(0)
    return bytes(blob), code_size


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    brn = bytearray(open(STOCK_BRN, "rb").read())
    orig_len = len(brn)
    orig_sum = sum(struct.unpack_from(f"<{orig_len // 4}I", brn, 0)) & 0xFFFFFFFF
    assert orig_sum == 0, f"Stock BRN u32 sum unexpected: 0x{orig_sum:08x}"

    # Offset of offset3 inside SPHOST.BRN
    off3 = struct.unpack_from("<I", brn, 20 + 2 * 4)[0]  # header offset[3]
    assert off3 == 0x612120, f"Unexpected offset3: 0x{off3:x}"

    def va_to_brn(va):
        return off3 + (va - BASE)

    # Verify original bytes before patching
    ver_off = va_to_brn(VA_VERSION_STR)
    assert brn[ver_off:ver_off + 15] == b"TJT12052018_V6\x00", "Version string mismatch!"

    hook_off = va_to_brn(VA_HOOK_SITE)
    orig_hook_word = struct.unpack_from("<I", brn, hook_off)[0]
    assert orig_hook_word == 0xE3000202, f"Hook site mismatch: 0x{orig_hook_word:08x}"

    # 1. Patch version string
    brn[ver_off:ver_off + 15] = b"TJT12052018_L1\x00"

    # 2. Patch hook site: B VA_CAVE
    hook_insn = enc_b(VA_HOOK_SITE, VA_CAVE, link=False)
    struct.pack_into("<I", brn, hook_off, hook_insn)

    # 3. Write code cave at VA_CAVE
    cave_blob, code_size = assemble_cave_clean(VA_CAVE)
    cave_off = va_to_brn(VA_CAVE)
    brn[cave_off:cave_off + len(cave_blob)] = cave_blob

    # 4. Recompute 32-bit additive checksum at header offset 0x1FC
    struct.pack_into("<I", brn, 0x1FC, 0)
    partial_sum = sum(struct.unpack_from(f"<{len(brn) // 4}I", brn, 0)) & 0xFFFFFFFF
    new_chk = (-partial_sum) & 0xFFFFFFFF
    struct.pack_into("<I", brn, 0x1FC, new_chk)

    # Verify final file integrity
    assert len(brn) == orig_len
    final_sum = sum(struct.unpack_from(f"<{len(brn) // 4}I", brn, 0)) & 0xFFFFFFFF
    assert final_sum == 0, f"Final checksum failed: 0x{final_sum:08x}"

    with open(OUT_BRN, "wb") as f:
        f.write(brn)

    print(f"Built {OUT_BRN} ({len(brn)} bytes)")
    print(f"  Checksum @ 0x1FC: 0x{new_chk:08x} (verified whole-file u32 sum = 0x{final_sum:08x})")
    print(f"  Version string  : {brn[ver_off:ver_off + 14].decode('ascii')}")

    # Round-trip disassemble hook site and cave with Capstone!
    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
    print("\n=== Verified Hook Site Disassembly ===")
    for insn in md.disasm(bytes(brn[hook_off:hook_off + 12]), VA_HOOK_SITE):
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str}")

    print("\n=== Verified Code Cave Disassembly ===")
    for insn in md.disasm(bytes(brn[cave_off:cave_off + code_size]), VA_CAVE):
        ann = ""
        if insn.mnemonic == "ldr" and "[pc" in insn.op_str:
            import re
            m = re.search(r"#(0x[0-9a-f]+|\d+)", insn.op_str)
            delta = int(m.group(1), 0) if m else 0
            pva = insn.address + 8 + delta
            val = struct.unpack_from("<I", brn, va_to_brn(pva))[0]
            if BASE <= val < BASE + 0x8F9000:
                s_off = va_to_brn(val)
                end = brn.find(b"\x00", s_off, s_off + 80)
                raw = bytes(brn[s_off:end])
                if raw and all(b in (10, 13) or 32 <= b <= 126 for b in raw):
                    ann = f" ; -> 0x{val:08x} {raw!r}"
                else:
                    # Check if argv array
                    arr = struct.unpack_from("<3I", brn, s_off)
                    strs = []
                    for a in arr:
                        if BASE <= a < BASE + 0x8F9000:
                            ao = va_to_brn(a)
                            ae = brn.find(b"\x00", ao, ao + 16)
                            strs.append(bytes(brn[ao:ae]).decode("ascii", "ignore"))
                    ann = f" ; -> 0x{val:08x} argv={strs}"
            else:
                ann = f" ; -> 0x{val:08x}"
        print(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str:24s}{ann}")


if __name__ == "__main__":
    main()
