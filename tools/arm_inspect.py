#!/usr/bin/env python3
"""
ARM32 annotated disassembler & xref helper for AKASO V50 Pro V6 (iCatch SPCA6500).
Base VA for offset3 is 0x40000000.
"""
import argparse
import re
import struct
import sys
import capstone

BASE = 0x40000000
DEFAULT_BIN = "firmware/carved/V6_181205/offset3"


class Firmware:
    def __init__(self, path=DEFAULT_BIN, base=BASE):
        self.path = path
        self.base = base
        self.data = open(path, "rb").read()
        self.end = base + len(self.data)
        self.md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
        self.md.detail = True
        self._fn_hint_cache = {}

    def read_u32(self, va):
        off = va - self.base
        if 0 <= off <= len(self.data) - 4:
            return struct.unpack_from("<I", self.data, off)[0]
        return None

    def read_cstr(self, va, max_len=96):
        off = va - self.base
        if not (0 <= off < len(self.data)):
            return None
        end = self.data.find(b"\x00", off, min(len(self.data), off + max_len))
        if end == -1 or end - off < 2:
            return None
        raw = self.data[off:end]
        # Allow printable ASCII plus \r\n\t and ANSI escape \x1b
        if all(b in (9, 10, 13, 27) or 32 <= b <= 126 for b in raw):
            return raw.decode("ascii", "ignore").replace("\n", "\\n").replace("\r", "\\r").replace("\x1b", "\\e")
        return None

    def find_string(self, needle: bytes):
        res = []
        pos = 0
        while True:
            idx = self.data.find(needle, pos)
            if idx == -1:
                break
            # Walk back to start of null-terminated string
            start = self.data.rfind(b"\x00", max(0, idx - 200), idx) + 1
            va = self.base + start
            res.append((va, self.read_cstr(va, 160)))
            pos = idx + len(needle)
        return res

    def find_u32_refs(self, target_va):
        packed = struct.pack("<I", target_va)
        refs = []
        pos = 0
        while True:
            idx = self.data.find(packed, pos)
            if idx == -1:
                break
            if idx % 4 == 0:
                refs.append(self.base + idx)
            pos = idx + 4
        return refs

    def find_bl_callers(self, target_va, code_end_off=0x7a0000):
        """Find all ARM BL instructions calling target_va."""
        callers = []
        # BL encoding: cond(31:28) 1011(27:24) imm24(23:0)
        # target = pc + 8 + (sign_extend(imm24) << 2)
        d = self.data
        base = self.base
        limit = min(len(d), code_end_off)
        for off in range(0, limit, 4):
            w = struct.unpack_from("<I", d, off)[0]
            if (w & 0x0F000000) == 0x0B000000:
                imm = w & 0x00FFFFFF
                if imm & 0x00800000:
                    imm -= 0x01000000
                dest = base + off + 8 + (imm << 2)
                if dest == target_va:
                    callers.append(base + off)
        return callers

    def find_func_start(self, va, max_back=0x2000):
        """Walk backward from va to find nearest PUSH/STMFD {..., lr} prologue."""
        off = (va - self.base) & ~3
        start_limit = max(0, off - max_back)
        for cur in range(off, start_limit, -4):
            w = struct.unpack_from("<I", self.data, cur)[0]
            # STMFD sp!, {..., lr}: cond=0xE, 0xE92D4xxx or 0xE92D5xxx..7xxx (bit 14 = lr)
            if (w & 0xFFFF4000) == 0xE92D4000:
                return self.base + cur
            # STR lr, [sp, #-4]! : 0xE52DE004
            if w == 0xE52DE004:
                return self.base + cur
        return va - 0x80

    def summarize_callee(self, va):
        """Peek into callee function to pull out up to 2 distinctive strings for annotation."""
        if va in self._fn_hint_cache:
            return self._fn_hint_cache[va]
        off = va - self.base
        if not (0 <= off < len(self.data) - 16):
            self._fn_hint_cache[va] = ""
            return ""
        hints = []
        for insn in self.md.disasm(self.data[off:off + 0x140], va):
            if insn.mnemonic == "ldr" and "[pc" in insn.op_str:
                m = re.search(r"\[pc(?:,\s*#(-?0x[0-9a-f]+|-?\d+))?\]", insn.op_str)
                if m:
                    delta = int(m.group(1), 0) if m.group(1) else 0
                    pool_va = insn.address + 8 + delta
                    val = self.read_u32(pool_va)
                    if val is not None:
                        s = self.read_cstr(val, 60)
                        if s and len(s) >= 4 and s not in hints:
                            hints.append(s)
                            if len(hints) >= 2:
                                break
            # Stop at function return (pop {..., pc} or bx lr)
            if (insn.mnemonic == "pop" and "pc" in insn.op_str) or (insn.mnemonic == "bx" and insn.op_str == "lr"):
                break
        res = " | ".join(repr(h) for h in hints)
        self._fn_hint_cache[va] = res
        return res

    def disasm_func(self, start_va, max_bytes=0x600):
        off = start_va - self.base
        out = []
        end_va = min(self.end, start_va + max_bytes)
        cur = start_va
        while cur < end_va:
            c_off = cur - self.base
            chunk = self.data[c_off:min(len(self.data), c_off + 64)]
            insns = list(self.md.disasm(chunk, cur, count=1))
            if not insns:
                w = self.read_u32(cur)
                s = self.read_cstr(w, 72) if w else None
                extra = f'  ; -> {s!r}' if s else ""
                out.append(f"  0x{cur:08x}: .word    0x{w:08x}{extra}")
                cur += 4
                continue
            insn = insns[0]
            ann = ""
            if insn.mnemonic == "ldr" and "[pc" in insn.op_str:
                m = re.search(r"\[pc(?:,\s*#(-?0x[0-9a-f]+|-?\d+))?\]", insn.op_str)
                if m:
                    delta = int(m.group(1), 0) if m.group(1) else 0
                    pool_va = insn.address + 8 + delta
                    val = self.read_u32(pool_va)
                    if val is not None:
                        s = self.read_cstr(val, 80)
                        if s:
                            ann = f" ; [0x{pool_va:08x}]=0x{val:08x} -> {s!r}"
                        else:
                            ann = f" ; [0x{pool_va:08x}]=0x{val:08x}"
            elif insn.mnemonic in ("bl", "blx") and insn.op_str.startswith("#0x"):
                dest = int(insn.op_str[1:], 16)
                hint = self.summarize_callee(dest)
                if hint:
                    ann = f" ; callee({hint})"
            out.append(f"  0x{insn.address:08x}: {insn.mnemonic:8s} {insn.op_str:32s}{ann}")
            cur += insn.size
            # Stop after unconditional return if past prologue
            if cur - start_va > 16 and insn.mnemonic == "pop" and "pc" in insn.op_str:
                break
        return "\n".join(out)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--bin", default=DEFAULT_BIN)
    sub = p.add_subparsers(dest="cmd", required=True)

    p_str = sub.add_parser("str")
    p_str.add_argument("needle")

    p_dis = sub.add_parser("dis")
    p_dis.add_argument("va")
    p_dis.add_argument("--size", type=lambda x: int(x, 0), default=0x500)
    p_dis.add_argument("--exact", action="store_true")

    p_call = sub.add_parser("callers")
    p_call.add_argument("va")

    args = p.parse_args()
    fw = Firmware(args.bin)

    if args.cmd == "str":
        hits = fw.find_string(args.needle.encode("utf-8"))
        for va, s in hits[:40]:
            refs = fw.find_u32_refs(va)
            fns = [hex(fw.find_func_start(r)) for r in refs[:8]]
            print(f"0x{va:08x} {s!r}")
            print(f"  pool_refs={[hex(r) for r in refs[:8]]}  func_starts={fns}")
    elif args.cmd == "dis":
        va = int(args.va, 0)
        start = va if args.exact else fw.find_func_start(va)
        print(f"=== Disassembly from 0x{start:08x} (query 0x{va:08x}) ===")
        print(fw.disasm_func(start, args.size))
    elif args.cmd == "callers":
        va = int(args.va, 0)
        cs = fw.find_bl_callers(va)
        print(f"Callers of 0x{va:08x}: {len(cs)}")
        for c in cs[:30]:
            fn = fw.find_func_start(c)
            print(f"  call @ 0x{c:08x}  in func 0x{fn:08x}  ({fw.summarize_callee(fn)})")


if __name__ == "__main__":
    main()
