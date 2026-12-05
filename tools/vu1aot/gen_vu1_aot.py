#!/usr/bin/env python3
"""Ahead-of-time translator: VU1 microcode -> C++.

Reads the images collected with PS2X_VU1_DUMP=1 (vu1_dump/img_*.bin + index.txt),
follows control flow from every recorded entry point and emits one C++ function
per program into the runtime (vu1_aot_generated.cpp). At run time the
interpreter checks whether the VU1 code memory holds the exact instructions a
translated program was built from and, if so, runs the native version.

Semantics follow the interpreter's fast mode (PS2X_VU1_ACCURATE unset):
  * upper and lower read the register file as it was before the pair; results
    are written at the end of the pair (upper wins over lower on the same VF);
  * FMAC operands/results are clamped like normalizeOperand (no MAC/status flags:
    programs that read them are not translated);
  * Q (DIV, 7 cycles) and CLIP flags (4 cycles) keep their latency, counted in
    instruction pairs; VI written by IALU/LQI/SQI ops is seen "old" by a branch
    in the very next pair;
  * XGKICK transfers the whole packet at issue.
Any instruction the generator does not know makes it skip that program; it then
keeps running in the interpreter.

Usage: gen_vu1_aot.py <vu1_dump dir> <output .cpp>
"""
import glob
import os
import struct
import sys

DUMP = sys.argv[1]
OUT = sys.argv[2]

BRANCH_OPS = {0x20, 0x21, 0x24, 0x25, 0x28, 0x29, 0x2C, 0x2D, 0x2E, 0x2F}


class Unsupported(Exception):
    pass


def sx(v, bits):
    m = 1 << (bits - 1)
    return (v & (m - 1)) - (v & m)


def lanes(dest):
    return [c for c in range(4) if dest & (8 >> c)]


# ----------------------------------------------------------------------------- analysis

def read_pair(img, pc):
    return struct.unpack_from("<II", img, pc)


def lower_info(lo):
    """(kind, details) for control flow."""
    op = lo >> 25
    if op in BRANCH_OPS:
        return op
    return None


def reachable(img, roots):
    """Pairs that can execute. Delay slots are included; they are only followed
    further when control actually reaches them as a normal instruction."""
    explored = set()
    emit = set()
    work = list(roots)
    while work:
        p = work.pop()
        while p not in explored and p + 8 <= len(img):
            explored.add(p)
            emit.add(p)
            lo, up = read_pair(img, p)
            ibit = up >> 31
            if not ibit:
                op = lo >> 25
                if op in BRANCH_OPS:
                    emit.add(p + 8)  # delay slot
                    if op in (0x24, 0x25):  # JR/JALR: dynamic
                        if op == 0x25:
                            work.append(p + 16)
                        break
                    tgt = (p + 8 + sx(lo & 0x7FF, 11) * 8) & 0x3FFF
                    work.append(tgt)
                    if op == 0x20:  # B
                        break
                    work.append(p + 16)  # not taken / BAL return
                    break
            if (up >> 30) & 1:  # E bit: delay slot then stop
                emit.add(p + 8)
                break
            p += 8
    return emit


# ----------------------------------------------------------------------------- emitters

def vf(r, c):
    return f"s.vf[{r}][{c}]"


class Pair:
    """Generates code for one instruction pair."""

    def __init__(self, pc, lo, up):
        self.pc, self.lo, self.up = pc, lo, up
        self.ibit = bool(up >> 31)
        self.ebit = bool((up >> 30) & 1)
        if (up >> 27) & 3:  # D/T bits
            raise Unsupported(f"D/T bit at {pc:#x}")
        self.code = []      # computation (reads pre-pair state)
        self.commit = []    # writes at the end of the pair
        self.reads_q = False
        self.reads_clip = False
        self.upper_vf = 0   # VF written by upper
        self.delay_vi = None  # VI written by a branch-delaying lower op
        self.branch = None  # (op, cond expr or None, target expr/int)
        self.lower_vf = None
        self.decode_upper()
        if self.ibit:
            imm = struct.unpack("<f", struct.pack("<I", lo))[0]
            self.commit.append(f"s.i = N({float_lit(lo)});")
        else:
            self.decode_lower()

    # -- upper ---------------------------------------------------------------
    def decode_upper(self):
        up = self.up
        op = up & 0x3F
        dest = (up >> 21) & 0xF
        ft, fs, fd = (up >> 16) & 0x1F, (up >> 11) & 0x1F, (up >> 6) & 0x1F
        L = lanes(dest)
        S = lambda c: f"N({vf(fs, c)})"
        T = lambda c: f"N({vf(ft, c)})"
        A = lambda c: f"N(s.acc[{c}])"
        Q = "N(qv)"
        I = "N(s.i)"

        def fmac(expr_fn, to_acc=False, normalize=True):
            if not L:
                return
            tmp = []
            for c in L:
                e = expr_fn(c)
                self.code.append(f"const float u{c} = {'N(' + e + ')' if normalize else e};")
                tmp.append(c)
            if to_acc:
                for c in tmp:
                    self.commit.append(f"s.acc[{c}] = u{c};")
            else:
                if fd == 0 and not to_acc:
                    return
                self.upper_vf = fd
                for c in tmp:
                    self.commit.append(f"{vf(fd, c)} = u{c};")

        def bc_(b):
            return lambda c: T(b)

        if op < 0x3C:
            if op <= 0x03:
                b = op & 3; fmac(lambda c: f"{S(c)} + {T(b)}")
            elif op <= 0x07:
                b = op & 3; fmac(lambda c: f"{S(c)} - {T(b)}")
            elif op <= 0x0B:
                b = op & 3; fmac(lambda c: f"{A(c)} + {S(c)} * {T(b)}")
            elif op <= 0x0F:
                b = op & 3; fmac(lambda c: f"{A(c)} - {S(c)} * {T(b)}")
            elif op <= 0x13:
                b = op & 3; fmac(lambda c: f"MAXF({S(c)}, {T(b)})", normalize=False)
            elif op <= 0x17:
                b = op & 3; fmac(lambda c: f"MINF({S(c)}, {T(b)})", normalize=False)
            elif op <= 0x1B:
                b = op & 3; fmac(lambda c: f"{S(c)} * {T(b)}")
            elif op == 0x1C:
                self.reads_q = True; fmac(lambda c: f"{S(c)} * {Q}")
            elif op == 0x1D:
                fmac(lambda c: f"MAXF({S(c)}, {I})", normalize=False)
            elif op == 0x1E:
                fmac(lambda c: f"{S(c)} * {I}")
            elif op == 0x1F:
                fmac(lambda c: f"MINF({S(c)}, {I})", normalize=False)
            elif op in (0x20, 0x22, 0x24, 0x26):
                src = Q if op in (0x20, 0x24) else I
                self.reads_q |= op in (0x20, 0x24)
                sign = "+" if op in (0x20, 0x22) else "-"
                fmac(lambda c: f"{S(c)} {sign} {src}")
            elif op in (0x21, 0x23, 0x25, 0x27):
                src = Q if op in (0x21, 0x25) else I
                self.reads_q |= op in (0x21, 0x25)
                sign = "+" if op in (0x21, 0x23) else "-"
                fmac(lambda c: f"{A(c)} {sign} {S(c)} * {src}")
            elif op == 0x28:
                fmac(lambda c: f"{S(c)} + {T(c)}")
            elif op == 0x29:
                fmac(lambda c: f"{A(c)} + {S(c)} * {T(c)}")
            elif op == 0x2A:
                fmac(lambda c: f"{S(c)} * {T(c)}")
            elif op == 0x2B:
                fmac(lambda c: f"MAXF({S(c)}, {T(c)})", normalize=False)
            elif op == 0x2C:
                fmac(lambda c: f"{S(c)} - {T(c)}")
            elif op == 0x2D:
                fmac(lambda c: f"{A(c)} - {S(c)} * {T(c)}")
            elif op == 0x2F:
                fmac(lambda c: f"MINF({S(c)}, {T(c)})", normalize=False)
            else:
                raise Unsupported(f"upper op {op:#x} at {self.pc:#x}")
            return

        sp = (up & 3) | ((up >> 4) & 0x7C)
        if sp == 0x2F:  # NOP
            return
        if sp <= 0x03:
            b = sp & 3; fmac(lambda c: f"{S(c)} + {T(b)}", to_acc=True)
        elif sp <= 0x07:
            b = sp & 3; fmac(lambda c: f"{S(c)} - {T(b)}", to_acc=True)
        elif sp <= 0x0B:
            b = sp & 3; fmac(lambda c: f"{A(c)} + {S(c)} * {T(b)}", to_acc=True)
        elif sp <= 0x0F:
            b = sp & 3; fmac(lambda c: f"{A(c)} - {S(c)} * {T(b)}", to_acc=True)
        elif 0x10 <= sp <= 0x13:  # ITOF*
            div = {0x10: None, 0x11: "16.0f", 0x12: "4096.0f", 0x13: "32768.0f"}[sp]
            for c in L:
                e = f"static_cast<float>(ITOB({vf(fs, c)}))"
                if div:
                    e += f" / {div}"
                self.code.append(f"const float u{c} = {e};")
            if ft:
                self.upper_vf = ft
                for c in L:
                    self.commit.append(f"{vf(ft, c)} = u{c};")
        elif 0x14 <= sp <= 0x17:  # FTOI*
            scale = {0x14: "1.0", 0x15: "16.0", 0x16: "4096.0", 0x17: "32768.0"}[sp]
            for c in L:
                self.code.append(f"const float u{c} = BTOF(FTOI({S(c)}, {scale}));")
            if ft:
                self.upper_vf = ft
                for c in L:
                    self.commit.append(f"{vf(ft, c)} = u{c};")
        elif sp <= 0x1B:
            b = sp & 3; fmac(lambda c: f"{S(c)} * {T(b)}", to_acc=True)
        elif sp == 0x1C:
            self.reads_q = True; fmac(lambda c: f"{S(c)} * {Q}", to_acc=True)
        elif sp == 0x1D:  # ABS
            for c in L:
                self.code.append(f"const float u{c} = std::fabs({S(c)});")
            if ft:
                self.upper_vf = ft
                for c in L:
                    self.commit.append(f"{vf(ft, c)} = u{c};")
        elif sp == 0x1E:
            fmac(lambda c: f"{S(c)} * {I}", to_acc=True)
        elif sp == 0x1F:  # CLIP
            self.code.append(f"const uint32_t clipFlags = CLIPF({vf(fs, 0)}, {vf(fs, 1)}, {vf(fs, 2)}, {vf(ft, 3)});")
            self.commit.append("x.clipPush(clipFlags);")
        elif sp in (0x20, 0x22, 0x24, 0x26):
            src = Q if sp in (0x20, 0x24) else I
            self.reads_q |= sp in (0x20, 0x24)
            sign = "+" if sp in (0x20, 0x22) else "-"
            fmac(lambda c: f"{S(c)} {sign} {src}", to_acc=True)
        elif sp in (0x21, 0x23, 0x25, 0x27):
            src = Q if sp in (0x21, 0x25) else I
            self.reads_q |= sp in (0x21, 0x25)
            sign = "+" if sp in (0x21, 0x23) else "-"
            fmac(lambda c: f"{A(c)} {sign} {S(c)} * {src}", to_acc=True)
        elif sp == 0x28:
            fmac(lambda c: f"{S(c)} + {T(c)}", to_acc=True)
        elif sp == 0x29:
            fmac(lambda c: f"{A(c)} + {S(c)} * {T(c)}", to_acc=True)
        elif sp == 0x2A:
            fmac(lambda c: f"{S(c)} * {T(c)}", to_acc=True)
        elif sp == 0x2C:
            fmac(lambda c: f"{S(c)} - {T(c)}", to_acc=True)
        elif sp == 0x2D:
            fmac(lambda c: f"{A(c)} - {S(c)} * {T(c)}", to_acc=True)
        else:
            raise Unsupported(f"upper special {sp:#x} at {self.pc:#x}")

    # -- lower ---------------------------------------------------------------
    def vf_write_lower(self, reg, dest, values):
        """values: list of expressions per component (index by c)."""
        if reg == 0:
            return
        L = lanes(dest)
        for c in L:
            self.code.append(f"const float l{c} = {values[c]};")
        self.lower_vf = (reg, L)

    def decode_lower(self):
        lo = self.lo
        self.lower_vf = None
        if lo in (0x00000000, 0x8000033C):
            return
        op = lo >> 25
        dest = (lo >> 21) & 0xF
        vit, vis, vid = (lo >> 16) & 0xF, (lo >> 11) & 0xF, (lo >> 6) & 0xF
        ft, fs = (lo >> 16) & 0x1F, (lo >> 11) & 0x1F
        imm11 = sx(lo & 0x7FF, 11)
        VI = lambda r: "0" if r == 0 else f"s.vi[{r}]"

        def vi_write(reg, expr, delays):
            if reg == 0:
                return
            self.code.append(f"const int32_t nv{reg} = {expr};")
            self.commit.append(f"s.vi[{reg}] = nv{reg};")
            if delays:
                self.delay_vi = reg

        if op == 0x00:  # LQ
            self.code.append(f"const uint8_t *lqp = x.mem + ((static_cast<uint32_t>({VI(vis)} + ({imm11})) * 16u) & x.memMask);")
            self.vf_write_lower(ft, dest, [f"LDF(lqp, {c})" for c in range(4)])
        elif op == 0x01:  # SQ
            self.code.append(f"uint8_t *sqp = x.mem + ((static_cast<uint32_t>({VI(vit)} + ({imm11})) * 16u) & x.memMask);")
            for c in lanes(dest):
                self.code.append(f"const float sv{c} = {vf(fs, c)};")
            for c in lanes(dest):
                self.commit.append(f"STF(sqp, {c}, sv{c});")
        elif op == 0x04:  # ILW
            comp = 0 if dest & 8 else 1 if dest & 4 else 2 if dest & 2 else 3
            self.code.append(f"const uint8_t *ilp = x.mem + ((static_cast<uint32_t>({VI(vis)} + ({imm11})) * 16u) & x.memMask);")
            vi_write(vit, f"static_cast<int32_t>(static_cast<int16_t>(LDU(ilp, {comp}) & 0xFFFFu))", False)
        elif op == 0x05:  # ISW
            self.code.append(f"uint8_t *isp = x.mem + ((static_cast<uint32_t>({VI(vis)} + ({imm11})) * 16u) & x.memMask);")
            self.code.append(f"const uint32_t isv = static_cast<uint32_t>(static_cast<uint16_t>({VI(vit)} & 0xFFFF));")
            for c in lanes(dest):
                self.commit.append(f"STU(isp, {c}, isv);")
        elif op == 0x08 or op == 0x09:  # IADDIU / ISUBIU
            imm = (lo & 0x7FF) | ((lo >> 10) & 0x7800)
            sign = "+" if op == 0x08 else "-"
            vi_write(vit, f"static_cast<int16_t>({VI(vis)} {sign} {imm})", True)
        elif op == 0x12:  # FCAND
            self.reads_clip = True
            vi_write(1, f"(x.clip() & {lo & 0xFFFFFF:#x}u) != 0u ? 1 : 0", False)
        elif op == 0x13:  # FCOR
            self.reads_clip = True
            vi_write(1, f"((x.clip() | {lo & 0xFFFFFF:#x}u) == 0xFFFFFFu) ? 1 : 0", False)
        elif op == 0x10:  # FCEQ
            self.reads_clip = True
            vi_write(1, f"(x.clip() == {lo & 0xFFFFFF:#x}u) ? 1 : 0", False)
        elif op == 0x1C:  # FCGET
            self.reads_clip = True
            vi_write(vit, "static_cast<int32_t>(x.clip() & 0x0FFFu)", False)
        elif op == 0x20:  # B
            self.branch = ("B", None, (self.pc + 8 + imm11 * 8) & 0x3FFF)
        elif op == 0x24:  # JR
            self.branch = ("JR", None, f"(static_cast<uint32_t>(static_cast<uint16_t>(x.rb({vis}))) * 8u) & 0x3FFFu")
        elif op in (0x28, 0x29, 0x2C, 0x2D, 0x2E, 0x2F):
            tgt = (self.pc + 8 + imm11 * 8) & 0x3FFF
            a = f"static_cast<int16_t>(x.rb({vis}))"
            b = f"static_cast<int16_t>(x.rb({vit}))"
            cond = {0x28: f"{a} == {b}", 0x29: f"{a} != {b}", 0x2C: f"{a} < 0", 0x2D: f"{a} > 0",
                    0x2E: f"{a} <= 0", 0x2F: f"{a} >= 0"}[op]
            self.branch = ("BC", cond, tgt)
        elif op == 0x40:
            funct = lo & 0x3F
            if funct == 0x30:
                vi_write(vid, f"static_cast<int16_t>({VI(vis)} + {VI(vit)})", True)
            elif funct == 0x31:
                vi_write(vid, f"static_cast<int16_t>({VI(vis)} - {VI(vit)})", True)
            elif funct == 0x32:
                imm5 = sx((lo >> 6) & 0x1F, 5)
                vi_write(vit, f"static_cast<int16_t>({VI(vis)} + ({imm5}))", True)
            elif funct == 0x34:
                vi_write(vid, f"({VI(vis)} & {VI(vit)})", True)
            elif funct == 0x35:
                vi_write(vid, f"({VI(vis)} | {VI(vit)})", True)
            elif funct in (0x3C, 0x3D, 0x3E, 0x3F):
                f2 = (lo & 3) | ((lo >> 4) & 0x7C)
                if f2 == 0x30:  # MOVE
                    self.vf_write_lower(ft, dest, [vf(fs, c) for c in range(4)])
                elif f2 == 0x31:  # MR32
                    self.vf_write_lower(ft, dest, [vf(fs, (c + 1) % 4) for c in range(4)])
                elif f2 == 0x34:  # LQI
                    self.code.append(f"const uint8_t *lqp = x.mem + ((static_cast<uint32_t>(static_cast<uint16_t>({VI(vis)})) * 16u) & x.memMask);")
                    self.vf_write_lower(ft, dest, [f"LDF(lqp, {c})" for c in range(4)])
                    vi_write(vis, f"static_cast<int16_t>({VI(vis)} + 1)", True)
                elif f2 == 0x35:  # SQI
                    self.code.append(f"uint8_t *sqp = x.mem + ((static_cast<uint32_t>(static_cast<uint16_t>({VI(vit)})) * 16u) & x.memMask);")
                    for c in lanes(dest):
                        self.code.append(f"const float sv{c} = {vf(fs, c)};")
                    for c in lanes(dest):
                        self.commit.append(f"STF(sqp, {c}, sv{c});")
                    vi_write(vit, f"static_cast<int16_t>({VI(vit)} + 1)", True)
                elif f2 == 0x38:  # DIV
                    fsf, ftf = (lo >> 21) & 3, (lo >> 23) & 3
                    self.code.append(f"const float divr = DIVQ(N({vf(fs, fsf)}), N({vf(ft, ftf)}));")
                    self.div = True
                elif f2 == 0x3B:  # WAITQ
                    self.waitq = True
                elif f2 == 0x3D:  # MFIR
                    self.vf_write_lower(ft, dest, [f"BTOF(static_cast<int32_t>(static_cast<int16_t>({VI(vis)} & 0xFFFF)))"] * 4)
                elif f2 == 0x68:  # XTOP
                    vi_write(vit, "static_cast<int32_t>(s.top & 0x3FFu)", False)
                elif f2 == 0x69:  # XITOP
                    vi_write(vit, "static_cast<int32_t>(s.itop & 0x3FFu)", False)
                elif f2 == 0x6C:  # XGKICK
                    self.code.append(f"const uint32_t kick = static_cast<uint32_t>(static_cast<uint16_t>({VI(vis)}));")
                    self.commit.append("x.xgkick(kick);")
                else:
                    raise Unsupported(f"lower special {f2:#x} at {self.pc:#x}")
            else:
                raise Unsupported(f"lower funct {funct:#x} at {self.pc:#x}")
        else:
            raise Unsupported(f"lower op {op:#x} at {self.pc:#x}")

    def emit(self, out, ind):
        """Code for the pair body (no control flow)."""
        if getattr(self, "waitq", False):
            out.append(ind + "x.waitQ();")
        if self.reads_q:
            out.append(ind + "x.tickQ();")
            out.append(ind + "const float qv = s.q;")
        if self.reads_clip:
            out.append(ind + "x.tickClip();")
        if getattr(self, "div", False):
            out.append(ind + "x.waitQ();")
        for l in self.code:
            out.append(ind + l)
        if getattr(self, "div", False):
            out.append(ind + "x.issueQ(divr);")
        # upper VF result first, lower may not overwrite the same register
        for l in self.commit:
            out.append(ind + l)
        if self.lower_vf:
            reg, L = self.lower_vf
            if reg != self.upper_vf:
                for c in L:
                    out.append(ind + f"{vf(reg, c)} = l{c};")
        if self.delay_vi:
            # old value for a branch in the next pair
            out.append(ind + f"x.bkReg = {self.delay_vi}; x.bkVal = bk_old;")
        else:
            out.append(ind + "x.bkReg = -1;")
        out.append(ind + "x.cycle();")

    def emit_with_backup(self, out, ind):
        if self.delay_vi:
            out.append(ind + f"const int32_t bk_old = s.vi[{self.delay_vi}];")
        self.emit(out, ind)


def float_lit(bits):
    return f"BTOF(static_cast<int32_t>({bits:#010x}u))"


# ----------------------------------------------------------------------------- program

def gen_program(name, img, entry, pcs):
    pairs = {}
    for pc in sorted(pcs):
        lo, up = read_pair(img, pc)
        pairs[pc] = Pair(pc, lo, up)
    for p in pairs.values():
        if p.branch and (p.pc + 8) in pairs and pairs[p.pc + 8].branch:
            raise Unsupported(f"branch in delay slot at {p.pc + 8:#x}")
        if p.ebit and p.branch:
            raise Unsupported(f"E bit on a branch at {p.pc:#x}")
        if p.ebit and (p.pc + 8) in pairs and pairs[p.pc + 8].branch:
            raise Unsupported(f"branch in E-bit delay slot at {p.pc:#x}")

    out = [f"static bool {name}(Vu1AotCtx &x)", "{", "    VU1State &s = x.s;", f"    goto L_{entry:04x};"]
    labels = sorted(pairs)
    for pc in labels:
        p = pairs[pc]
        out.append(f"L_{pc:04x}:")
        out.append("    {")
        out.append("        if (x.budget-- == 0) { s.pc = %#x; return false; }" % pc)
        p.emit_with_backup(out, "        ")
        out.append("    }")
        nxt = pc + 8
        if (p.branch or p.ebit) and nxt not in pairs:
            raise Unsupported(f"missing delay slot {nxt:#x}")
        # control flow after this pair
        if p.branch:
            kind, cond, tgt = p.branch
            # condition must use the registers as seen by the branch pair: emit it before the body
            # (handled by inserting the evaluation at the top of the block, see below)
            out.append(f"    // delay slot {nxt:#x}")
            out.append("    {")
            pairs[nxt].emit_with_backup(out, "        ")
            out.append("    }")
            if kind == "B":
                out.append(f"    goto L_{tgt:04x};")
            elif kind == "BC":
                fall = nxt + 8
                out.append(f"    if (br_{pc:04x}) goto L_{tgt:04x};")
                out.append(f"    goto L_{fall:04x};" if fall in pairs else f"    s.pc = {fall:#x}; return false;")
            elif kind == "JR":
                out.append(f"    switch (jr_{pc:04x})")
                out.append("    {")
                for t in labels:
                    out.append(f"    case {t:#x}: goto L_{t:04x};")
                out.append(f"    default: ps2xVu1DumpNoteJr(jr_{pc:04x}); s.pc = jr_{pc:04x}; return false;")
                out.append("    }")
        elif p.ebit:
            out.append(f"    // E bit: delay slot {nxt:#x} then end")
            out.append("    {")
            pairs[nxt].emit_with_backup(out, "        ")
            out.append("    }")
            out.append(f"    s.pc = {(nxt + 8) & 0x3FFF:#x};")
            out.append("    return true;")
        else:
            if nxt in pairs:
                out.append(f"    goto L_{nxt:04x};")
            else:
                out.append(f"    s.pc = {nxt:#x}; return false;")
    out.append("}")

    # branch condition / JR target must be computed inside the branch pair before its writes.
    text = "\n".join(out)
    for pc in labels:
        p = pairs[pc]
        if not p.branch:
            continue
        kind, cond, tgt = p.branch
        head = f"L_{pc:04x}:\n    {{\n        if (x.budget-- == 0) {{ s.pc = {pc:#x}; return false; }}\n"
        if kind == "BC":
            decl = f"L_{pc:04x}:\n    bool br_{pc:04x};\n    {{\n        if (x.budget-- == 0) {{ s.pc = {pc:#x}; return false; }}\n        br_{pc:04x} = {cond};\n"
        elif kind == "JR":
            decl = f"L_{pc:04x}:\n    uint32_t jr_{pc:04x};\n    {{\n        if (x.budget-- == 0) {{ s.pc = {pc:#x}; return false; }}\n        jr_{pc:04x} = {tgt};\n"
        else:
            continue
        assert head in text
        text = text.replace(head, decl, 1)
    return text


def main():
    idx = []
    with open(os.path.join(DUMP, "index.txt")) as f:
        for line in f:
            h, pc, cnt = line.split()
            idx.append((h, int(pc, 16), int(cnt)))
    imgs = {}
    for path in glob.glob(os.path.join(DUMP, "img_*.bin")):
        imgs[os.path.basename(path)[4:20]] = open(path, "rb").read()

    # Microcode images whose results depend on VU pipeline timing (stalls, flag/Q latency). The translated
    # code and the fast interpreter do not model that, so these run in the pipeline-accurate interpreter.
    #   ae063ec5122699e0: Da Bridge sky (drawn as diagonal streaks otherwise)
    ACCURATE_IMAGES = {("ae063ec5122699e0", 0x60)}  # (image hash, entry pc)
    programs = []   # (name, entry, [(pc, lo, up)], code, accurate)
    seen_keys = {}
    skipped = []
    jr_targets = {}
    for h, pc, cnt in idx:
        if pc & 0x20000:  # recorded JR target
            jr_targets.setdefault(h, set()).add(pc & 0x3FFF)
    for h, pc, cnt in sorted(idx, key=lambda t: -t[2]):
        if pc & 0x30000:  # MSCNT resume points / JR targets are not program entries
            continue
        img = imgs.get(h)
        if img is None:
            continue
        pcs = reachable(img, [pc] + sorted(jr_targets.get(h, ())))
        key = (pc, tuple((p,) + read_pair(img, p) for p in sorted(pcs)))
        if key in seen_keys:
            continue
        name = f"vu1prog_{len(programs)}_{pc:04x}"
        try:
            code = gen_program(name, img, pc, pcs)
        except Unsupported as e:
            skipped.append((h, pc, str(e)))
            continue
        seen_keys[key] = name
        programs.append((name, pc, key[1], code, (h, pc) in ACCURATE_IMAGES))

    with open(OUT, "w") as o:
        o.write(PRELUDE)
        for name, pc, pairs, code, acc in programs:
            o.write(code + "\n\n")
            o.write(f"static const uint32_t {name}_check[] = {{\n")
            for (p, lo, up) in pairs:
                o.write(f"    {p:#x}u, {lo:#010x}u, {up:#010x}u,\n")
            o.write("};\n\n")
        o.write("static const Vu1AotProgram kVu1AotPrograms[] = {\n")
        for name, pc, pairs, code, acc in programs:
            o.write(f"    {{{pc:#x}u, {len(pairs)}u, {name}_check, {name}, {'true' if acc else 'false'}}},\n")
        if not programs:
            o.write("    {0u, 0u, nullptr, nullptr, false},\n")
        o.write("};\n")
        o.write(f"static const size_t kVu1AotProgramCount = {len(programs)}u;\n")
        o.write("} // namespace vu1aot_gen\n\n")
        o.write(POSTLUDE)
    print(f"[vu1aot] {len(programs)} programs translated, {len(skipped)} skipped -> {OUT}")
    for h, pc, why in skipped:
        print(f"[vu1aot]   skipped {h} @{pc:#x}: {why}")


PRELUDE = r'''// Generated by tools/vu1aot/gen_vu1_aot.py - do not edit.
// VU1 microcode translated ahead of time from the game's own VU programs.
#pragma GCC optimize("fp-contract=off")
#include "runtime/ps2_vu1.h"
#include "runtime/ps2_memory.h"
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace vu1aot_gen
{
namespace
{
    inline float BTOF(int32_t v) { float f; std::memcpy(&f, &v, 4); return f; }
    inline int32_t ITOB(float f) { int32_t v; std::memcpy(&v, &f, 4); return v; }
    inline uint32_t FTOB(float f) { uint32_t v; std::memcpy(&v, &f, 4); return v; }
    inline float N(float value)
    {
        uint32_t bits;
        std::memcpy(&bits, &value, 4);
        const uint32_t e = (bits >> 23) & 0xFFu;
        if (__builtin_expect(e == 0u, 0))
            bits &= 0x80000000u;
        else if (__builtin_expect(e == 0xFFu, 0))
            bits = (bits & 0x80000000u) | 0x7F7FFFFFu;
        else
            return value;
        std::memcpy(&value, &bits, 4);
        return value;
    }
    inline float MAXF(float a, float b) { return a > b ? a : b; }
    inline float MINF(float a, float b) { return a < b ? a : b; }
    inline int32_t FTOI(float value, double scale)
    {
        const double scaled = static_cast<double>(value) * scale;
        if (scaled >= static_cast<double>(std::numeric_limits<int32_t>::max()))
            return std::numeric_limits<int32_t>::max();
        if (scaled <= static_cast<double>(std::numeric_limits<int32_t>::min()))
            return std::numeric_limits<int32_t>::min();
        return static_cast<int32_t>(scaled);
    }
    inline float LDF(const uint8_t *p, int c) { float f; std::memcpy(&f, p + c * 4, 4); return f; }
    inline uint32_t LDU(const uint8_t *p, int c) { uint32_t v; std::memcpy(&v, p + c * 4, 4); return v; }
    inline void STF(uint8_t *p, int c, float f) { std::memcpy(p + c * 4, &f, 4); }
    inline void STU(uint8_t *p, int c, uint32_t v) { std::memcpy(p + c * 4, &v, 4); }
    inline float DIVQ(float num, float den)
    {
        float r;
        if (den == 0.0f)
            r = std::signbit(num) != std::signbit(den) ? -std::numeric_limits<float>::max()
                                                       : std::numeric_limits<float>::max();
        else
            r = num / den;
        return N(r);
    }
    inline uint32_t CLIPF(float x, float y, float z, float w)
    {
        uint32_t wBits;
        std::memcpy(&wBits, &w, 4);
        const int32_t limit = (wBits & 0x7F800000u) != 0u ? static_cast<int32_t>(wBits & 0x7FFFFFFFu) : 0x007FFFFF;
        auto ex = [limit](float v, uint32_t signMask) {
            uint32_t b;
            std::memcpy(&b, &v, 4);
            b ^= signMask;
            int32_t o;
            std::memcpy(&o, &b, 4);
            return o > limit;
        };
        uint32_t f = 0u;
        if (ex(x, 0u)) f |= 0x01u;
        if (ex(x, 0x80000000u)) f |= 0x02u;
        if (ex(y, 0u)) f |= 0x04u;
        if (ex(y, 0x80000000u)) f |= 0x08u;
        if (ex(z, 0u)) f |= 0x10u;
        if (ex(z, 0x80000000u)) f |= 0x20u;
        return f;
    }
}

} // namespace vu1aot_gen
#include <algorithm>
#include <atomic>
#include <chrono>
#include <vector>
extern std::atomic<uint32_t> g_ps2xVuAccBits; // ps2_vu1_core.cpp
extern std::atomic<uint32_t> g_ps2xVuAccMask;
extern bool g_ps2xVuRunAccurate;
void ps2xVu1DumpNoteJr(uint32_t target); // ps2_vu1_core.cpp (PS2X_VU1_DUMP)
namespace vu1aot_gen
{
struct Vu1AotCtx
{
    VU1Interpreter &vu;
    VU1State &s;
    uint8_t *mem;
    uint32_t memMask;
    uint64_t cyc = 0;
    uint64_t budget = 4000000;
    // Q (FDIV): visible 7 pairs after issue
    bool qValid = false;
    uint64_t qReady = 0;
    float qPend = 0.0f;
    // CLIP flags: visible 4 pairs after issue
    uint32_t workingClip = 0;
    uint32_t clipN = 0;
    uint64_t clipReady[8]{};
    uint32_t clipVal[8]{};
    // VI written by the previous pair (old value seen by a branch)
    int bkReg = -1;
    int32_t bkVal = 0;

    void cycle() { ++cyc; }
    void tickQ()
    {
        if (qValid && cyc >= qReady)
        {
            s.q = qPend;
            qValid = false;
        }
    }
    void waitQ()
    {
        if (qValid)
        {
            if (cyc < qReady)
                cyc = qReady;
            s.q = qPend;
            qValid = false;
        }
    }
    void issueQ(float v)
    {
        qPend = v;
        qReady = cyc + 7u;
        qValid = true;
    }
    void clipPush(uint32_t flags)
    {
        workingClip = ((workingClip << 6) | (flags & 0x3Fu)) & 0xFFFFFFu;
        if (clipN == 8u)
        {
            s.clip = clipVal[0];
            std::memmove(clipReady, clipReady + 1, 7 * sizeof(uint64_t));
            std::memmove(clipVal, clipVal + 1, 7 * sizeof(uint32_t));
            --clipN;
        }
        clipReady[clipN] = cyc + 4u;
        clipVal[clipN] = workingClip;
        ++clipN;
    }
    void tickClip()
    {
        uint32_t done = 0;
        while (done < clipN && clipReady[done] <= cyc)
        {
            s.clip = clipVal[done];
            ++done;
        }
        if (done)
        {
            std::memmove(clipReady, clipReady + done, (clipN - done) * sizeof(uint64_t));
            std::memmove(clipVal, clipVal + done, (clipN - done) * sizeof(uint32_t));
            clipN -= done;
        }
    }
    uint32_t clip()
    {
        return s.clip;
    }
    int32_t rb(int reg) const
    {
        if (reg == 0)
            return 0;
        if (reg == bkReg)
            return bkVal;
        return s.vi[reg];
    }
    void xgkick(uint32_t qwordAddress);
    void finish()
    {
        if (qValid)
        {
            s.q = qPend;
            qValid = false;
        }
        for (uint32_t i = 0; i < clipN; ++i)
            s.clip = clipVal[i];
        clipN = 0;
        s.vf[0][0] = 0.0f;
        s.vf[0][1] = 0.0f;
        s.vf[0][2] = 0.0f;
        s.vf[0][3] = 1.0f;
        s.vi[0] = 0;
    }
};

struct Vu1AotProgram
{
    uint32_t entry;
    uint32_t pairCount;
    const uint32_t *check; // pc, lower, upper triples
    bool (*fn)(Vu1AotCtx &);
    bool accurate; // needs VU pipeline timing: run in the accurate interpreter instead
};

'''

POSTLUDE = r'''
// Interpreter hooks (friend of VU1Interpreter)
using vu1aot_gen::Vu1AotCtx;
using vu1aot_gen::Vu1AotProgram;
using vu1aot_gen::kVu1AotPrograms;
using vu1aot_gen::kVu1AotProgramCount;

struct Vu1Aot
{
    static void xgkick(VU1Interpreter &vu, uint32_t qwordAddress)
    {
        vu.startXgkick(qwordAddress);
        if (vu.m_xgkick.active)
        {
            vu.m_xgkick.cycleCredit = 0x40000000u;
            vu.progressXgkick();
            if (vu.m_xgkick.active)
                vu.finishXgkick();
        }
    }

    static const Vu1AotProgram *find(const uint8_t *code, uint32_t codeSize, uint32_t pc)
    {
        for (size_t i = 0; i < kVu1AotProgramCount; ++i)
        {
            const Vu1AotProgram &p = kVu1AotPrograms[i];
            if (!p.fn || p.entry != pc)
                continue;
            bool match = true;
            for (uint32_t k = 0; k < p.pairCount && match; ++k)
            {
                const uint32_t at = p.check[k * 3];
                if (at + 8u > codeSize)
                {
                    match = false;
                    break;
                }
                uint32_t lo, up;
                std::memcpy(&lo, code + at, 4);
                std::memcpy(&up, code + at + 4, 4);
                match = lo == p.check[k * 3 + 1] && up == p.check[k * 3 + 2];
            }
            if (match)
                return &p;
        }
        return nullptr;
    }

    static bool entry(VU1Interpreter &vu, uint8_t *code, uint32_t codeSize, uint8_t *data, uint32_t dataSize,
                      uint64_t generation, uint32_t pc, bool *ranNative)
    {
        *ranNative = false;
        if (kVu1AotProgramCount == 0)
            return false;
        const bool done = run(vu, code, codeSize, data, dataSize, generation, pc, ranNative);
        return done;
    }

    static inline thread_local uint64_t s_kickNs = 0;

    static void profile(size_t index, uint32_t entry, uint64_t ns)
    {
        struct Stat { uint64_t calls = 0, ns = 0, kickNs = 0; uint32_t entry = 0; };
        static std::vector<Stat> s_stats;
        static auto s_since = std::chrono::steady_clock::now();
        if (s_stats.size() < static_cast<size_t>(kVu1AotProgramCount))
            s_stats.resize(static_cast<size_t>(kVu1AotProgramCount));
        Stat &st = s_stats[index];
        ++st.calls;
        st.ns += ns;
        st.kickNs += s_kickNs;
        st.entry = entry;
        const auto now = std::chrono::steady_clock::now();
        const double secs = std::chrono::duration<double>(now - s_since).count();
        if (secs < 5.0)
            return;
        s_since = now;
        std::vector<size_t> order;
        uint64_t total = 0, totalKick = 0;
        for (size_t i = 0; i < s_stats.size(); ++i)
            if (s_stats[i].calls)
            {
                order.push_back(i);
                total += s_stats[i].ns;
                totalKick += s_stats[i].kickNs;
            }
        std::sort(order.begin(), order.end(), [](size_t a, size_t b) { return s_stats[a].ns > s_stats[b].ns; });
        std::fprintf(stderr, "[vu1prof] all programs: %.1f ms/s, of it handing to the GS (xgkick) %.1f ms/s\n",
                     total / 1e6 / secs, totalKick / 1e6 / secs);
        for (size_t k = 0; k < order.size() && k < 8; ++k)
        {
            const Stat &t = s_stats[order[k]];
            std::fprintf(stderr, "[vu1prof]   #%zu entry=%#x  %.0f calls/s  %.1f ms/s (xgkick %.1f)  %.1f us/call\n", order[k], t.entry,
                         t.calls / secs, t.ns / 1e6 / secs, t.kickNs / 1e6 / secs, t.ns / 1e3 / static_cast<double>(t.calls));
        }
        for (Stat &t : s_stats)
            t = Stat{};
    }

    // Returns true when the program ran to its end (E bit).
    static bool run(VU1Interpreter &vu, uint8_t *code, uint32_t codeSize, uint8_t *data, uint32_t dataSize,
                    uint64_t generation, uint32_t pc, bool *ranNative)
    {
        static const bool noAot = std::getenv("PS2X_VU1_NO_AOT") != nullptr;
        const bool disabled = noAot || g_ps2xVuAccBits.load(std::memory_order_relaxed) != 0u;
        if (disabled || kVu1AotProgramCount == 0)
            return false;
        // cache: one lookup per (code generation, entry pc)
        struct Slot { uint64_t gen; uint32_t pc; const Vu1AotProgram *prog; };
        static Slot cache[16];
        static uint32_t next = 0;
        const Vu1AotProgram *prog = nullptr;
        bool found = false;
        for (const Slot &slot : cache)
        {
            if (slot.gen == generation + 1 && slot.pc == pc)
            {
                prog = slot.prog;
                found = true;
                break;
            }
        }
        if (!found)
        {
            prog = find(code, codeSize, pc);
            cache[next] = {generation + 1, pc, prog};
            next = (next + 1) % 16u;
        }
        if (!prog)
            return false;
        // claude_ctl/vu.txt "<bits> <hexmask>" flips the choice per program index (experiments);
        // PS2X_VU1_FAST_ALL=1 ignores the built-in list.
        static const bool fastAll = std::getenv("PS2X_VU1_FAST_ALL") != nullptr;
        const bool flip = ((g_ps2xVuAccMask.load(std::memory_order_relaxed) >> static_cast<uint32_t>(prog - kVu1AotPrograms)) & 1u) != 0u;
        if ((prog->accurate && !fastAll) != flip)
        {
            g_ps2xVuRunAccurate = true;
            return false;
        }
        *ranNative = true;

        // PS2X_VU1_PROFILE=1: time per program, with the part spent handing geometry to the GS (xgkick) apart,
        // as the top programs every 5 seconds
        static const bool s_profile = std::getenv("PS2X_VU1_PROFILE") != nullptr;
        const auto t0 = s_profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        if (s_profile)
            s_kickNs = 0;

        Vu1AotCtx x{vu, vu.m_state, data, dataSize - 1u};
        x.workingClip = vu.m_workingClip;
        const int previous = std::fegetround();
        std::fesetround(FE_TOWARDZERO);
        const bool done = prog->fn(x);
        std::fesetround(previous);
        x.finish();
        vu.m_workingClip = x.workingClip;
        vu.m_cycle += x.cyc;
        vu.m_state.cycles = vu.m_cycle;
        if (s_profile)
            profile(static_cast<size_t>(prog - kVu1AotPrograms), prog->entry,
                    static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()));
        static uint64_t s_runs = 0, s_bail = 0;
        ++s_runs;
        if (!done && ++s_bail <= 8)
            std::fprintf(stderr, "[vu1aot] program @%#x left native code at pc %#x (falls back to interpreter)\n",
                         pc, vu.m_state.pc);
        return done;
    }
};

void vu1aot_gen::Vu1AotCtx::xgkick(uint32_t qwordAddress)
{
    static const bool s_profile = std::getenv("PS2X_VU1_PROFILE") != nullptr;
    if (!s_profile)
    {
        Vu1Aot::xgkick(vu, qwordAddress);
        return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    Vu1Aot::xgkick(vu, qwordAddress);
    Vu1Aot::s_kickNs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
}

// returns true when the program finished natively; *ranNative tells whether any native code ran
bool ps2xVu1AotRun(VU1Interpreter &vu, uint8_t *code, uint32_t codeSize, uint8_t *data, uint32_t dataSize,
                   uint64_t generation, uint32_t pc, bool *ranNative)
{
    return Vu1Aot::entry(vu, code, codeSize, data, dataSize, generation, pc, ranNative);
}
'''

if __name__ == "__main__":
    main()
