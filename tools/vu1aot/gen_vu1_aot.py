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
    programs that read them are not translated). All four lanes go through one SSE
    instruction: with the processor set to round toward zero, flush tiny results
    and read denormals as zero (run() does that), only infinities and NaNs in the
    operands need clamping, and no result can overflow to infinity;
  * VF, VI, ACC, Q and I live in local variables for the length of a program and
    go back to VU1State at the end, so the compiler can keep them in registers;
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

def vf(r):
    return f"f{r}"


def lane_mask(dest):
    """dest (x is bit 3) -> blend mask (x is bit 0)."""
    return sum(1 << c for c in lanes(dest))


def splat(expr, c):
    return f"SPLAT<{c}>({expr})"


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
        self.vfs = {0}      # VF, VI used by the pair, to declare the locals
        self.vis = set()
        self.decode_upper()
        if self.ibit:
            imm = struct.unpack("<f", struct.pack("<I", lo))[0]
            self.commit.append(f"ireg = N({float_lit(lo)});")
        else:
            self.decode_lower()

    # -- upper ---------------------------------------------------------------
    def decode_upper(self):
        up = self.up
        op = up & 0x3F
        dest = (up >> 21) & 0xF
        ft, fs, fd = (up >> 16) & 0x1F, (up >> 11) & 0x1F, (up >> 6) & 0x1F
        L = lanes(dest)
        S = f"CL({vf(fs)})"
        T = f"CL({vf(ft)})"
        A = "CL(acc)"
        Q = "CL(_mm_set1_ps(qv))"
        I = "CL(_mm_set1_ps(ireg))"
        TB = lambda b: splat(T, b)
        # MAX/MINI hand an operand through, so there denormals have to be flushed by hand
        SN, TN = f"NV({vf(fs)})", f"NV({vf(ft)})"
        self.vfs |= {fs, ft, fd}

        def result(expr, reg):
            """reg: VF number or None for ACC."""
            if not L or reg == 0:
                return
            self.code.append(f"const __m128 u = {expr};")
            name = "acc" if reg is None else vf(reg)
            if reg is not None:
                self.upper_vf = reg
            m = lane_mask(dest)
            self.commit.append(f"{name} = u;" if m == 15 else f"{name} = _mm_blend_ps({name}, u, {m});")

        def fmac(expr, to_acc=False):
            result(expr, None if to_acc else fd)

        add = lambda a, b, sign="+": f"_mm_{'add' if sign == '+' else 'sub'}_ps({a}, {b})"
        mul = lambda a, b: f"_mm_mul_ps({a}, {b})"
        mx = lambda a, b: f"_mm_max_ps({a}, {b})"
        mn = lambda a, b: f"_mm_min_ps({a}, {b})"

        if op < 0x3C:
            b = op & 3
            if op <= 0x03:
                fmac(add(S, TB(b)))
            elif op <= 0x07:
                fmac(add(S, TB(b), "-"))
            elif op <= 0x0B:
                fmac(add(A, mul(S, TB(b))))
            elif op <= 0x0F:
                fmac(add(A, mul(S, TB(b)), "-"))
            elif op <= 0x13:
                fmac(mx(SN, splat(TN, b)))
            elif op <= 0x17:
                fmac(mn(SN, splat(TN, b)))
            elif op <= 0x1B:
                fmac(mul(S, TB(b)))
            elif op == 0x1C:
                self.reads_q = True; fmac(mul(S, Q))
            elif op == 0x1D:
                fmac(mx(SN, "NV(_mm_set1_ps(ireg))"))
            elif op == 0x1E:
                fmac(mul(S, I))
            elif op == 0x1F:
                fmac(mn(SN, "NV(_mm_set1_ps(ireg))"))
            elif op in (0x20, 0x22, 0x24, 0x26):
                self.reads_q |= op in (0x20, 0x24)
                fmac(add(S, Q if op in (0x20, 0x24) else I, "+" if op in (0x20, 0x22) else "-"))
            elif op in (0x21, 0x23, 0x25, 0x27):
                self.reads_q |= op in (0x21, 0x25)
                fmac(add(A, mul(S, Q if op in (0x21, 0x25) else I), "+" if op in (0x21, 0x23) else "-"))
            elif op == 0x28:
                fmac(add(S, T))
            elif op == 0x29:
                fmac(add(A, mul(S, T)))
            elif op == 0x2A:
                fmac(mul(S, T))
            elif op == 0x2B:
                fmac(mx(SN, TN))
            elif op == 0x2C:
                fmac(add(S, T, "-"))
            elif op == 0x2D:
                fmac(add(A, mul(S, T), "-"))
            elif op == 0x2F:
                fmac(mn(SN, TN))
            else:
                raise Unsupported(f"upper op {op:#x} at {self.pc:#x}")
            return

        sp = (up & 3) | ((up >> 4) & 0x7C)
        b = sp & 3
        if sp == 0x2F:  # NOP
            return
        if sp <= 0x03:
            fmac(add(S, TB(b)), True)
        elif sp <= 0x07:
            fmac(add(S, TB(b), "-"), True)
        elif sp <= 0x0B:
            fmac(add(A, mul(S, TB(b))), True)
        elif sp <= 0x0F:
            fmac(add(A, mul(S, TB(b)), "-"), True)
        elif 0x10 <= sp <= 0x13:  # ITOF*
            e = f"_mm_cvtepi32_ps(_mm_castps_si128({vf(fs)}))"
            div = {0x10: None, 0x11: "16.0f", 0x12: "4096.0f", 0x13: "32768.0f"}[sp]
            result(f"_mm_mul_ps({e}, _mm_set1_ps(1.0f / {div}))" if div else e, ft)
        elif 0x14 <= sp <= 0x17:  # FTOI*
            scale = {0x14: "1.0f", 0x15: "16.0f", 0x16: "4096.0f", 0x17: "32768.0f"}[sp]
            result(f"FTOI4({S}, {scale})", ft)
        elif sp <= 0x1B:
            fmac(mul(S, TB(b)), True)
        elif sp == 0x1C:
            self.reads_q = True; fmac(mul(S, Q), True)
        elif sp == 0x1D:  # ABS
            result(f"_mm_and_ps({SN}, _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF)))", ft)
        elif sp == 0x1E:
            fmac(mul(S, I), True)
        elif sp == 0x1F:  # CLIP
            self.code.append(f"const uint32_t clipFlags = CLIPF({vf(fs)}, {vf(ft)});")
            self.commit.append("x.clipPush(clipFlags, cyc);")
        elif sp in (0x20, 0x22, 0x24, 0x26):
            self.reads_q |= sp in (0x20, 0x24)
            fmac(add(S, Q if sp in (0x20, 0x24) else I, "+" if sp in (0x20, 0x22) else "-"), True)
        elif sp in (0x21, 0x23, 0x25, 0x27):
            self.reads_q |= sp in (0x21, 0x25)
            fmac(add(A, mul(S, Q if sp in (0x21, 0x25) else I), "+" if sp in (0x21, 0x23) else "-"), True)
        elif sp == 0x28:
            fmac(add(S, T), True)
        elif sp == 0x29:
            fmac(add(A, mul(S, T)), True)
        elif sp == 0x2A:
            fmac(mul(S, T), True)
        elif sp == 0x2C:
            fmac(add(S, T, "-"), True)
        elif sp == 0x2D:
            fmac(add(A, mul(S, T), "-"), True)
        else:
            raise Unsupported(f"upper special {sp:#x} at {self.pc:#x}")

    # -- lower ---------------------------------------------------------------
    def vf_write_lower(self, reg, dest, value):
        """value: expression for all four lanes."""
        m = lane_mask(dest)
        if reg == 0 or not m:
            return
        self.code.append(f"const __m128 l = {value};")
        self.lower_vf = (reg, m)

    def store(self, dest, value):
        """value to the quadword at sqp, only the lanes of dest."""
        m = lane_mask(dest)
        if not m:
            return
        self.code.append(f"const __m128 sv = {value};")
        self.commit.append("STQ(sqp, sv);" if m == 15 else f"STQ(sqp, _mm_blend_ps(LDQ(sqp), sv, {m}));")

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
        VI = lambda r: "0" if r == 0 else f"i{r}"
        RB = lambda r: "0" if r == 0 else f"(bkReg == {r} ? bkVal : i{r})"
        self.vfs |= {ft, fs}
        self.vis |= {vit, vis, vid, 1}

        def vi_write(reg, expr, delays):
            if reg == 0:
                return
            self.code.append(f"const int32_t nv{reg} = {expr};")
            self.commit.append(f"i{reg} = nv{reg};")
            if delays:
                self.delay_vi = reg

        if op == 0x00:  # LQ
            self.code.append(f"const uint8_t *lqp = x.mem + ((static_cast<uint32_t>({VI(vis)} + ({imm11})) * 16u) & x.memMask);")
            self.vf_write_lower(ft, dest, "LDQ(lqp)")
        elif op == 0x01:  # SQ
            self.code.append(f"uint8_t *sqp = x.mem + ((static_cast<uint32_t>({VI(vit)} + ({imm11})) * 16u) & x.memMask);")
            self.store(dest, vf(fs))
        elif op == 0x04:  # ILW
            comp = 0 if dest & 8 else 1 if dest & 4 else 2 if dest & 2 else 3
            self.code.append(f"const uint8_t *ilp = x.mem + ((static_cast<uint32_t>({VI(vis)} + ({imm11})) * 16u) & x.memMask);")
            vi_write(vit, f"static_cast<int32_t>(static_cast<int16_t>(LDU(ilp, {comp}) & 0xFFFFu))", False)
        elif op == 0x05:  # ISW
            self.code.append(f"uint8_t *sqp = x.mem + ((static_cast<uint32_t>({VI(vis)} + ({imm11})) * 16u) & x.memMask);")
            self.store(dest, f"_mm_castsi128_ps(_mm_set1_epi32({VI(vit)} & 0xFFFF))")
        elif op == 0x08 or op == 0x09:  # IADDIU / ISUBIU
            imm = (lo & 0x7FF) | ((lo >> 10) & 0x7800)
            sign = "+" if op == 0x08 else "-"
            vi_write(vit, f"static_cast<int16_t>({VI(vis)} {sign} {imm})", True)
        elif op == 0x12:  # FCAND
            self.reads_clip = True
            vi_write(1, f"(s.clip & {lo & 0xFFFFFF:#x}u) != 0u ? 1 : 0", False)
        elif op == 0x13:  # FCOR
            self.reads_clip = True
            vi_write(1, f"((s.clip | {lo & 0xFFFFFF:#x}u) == 0xFFFFFFu) ? 1 : 0", False)
        elif op == 0x10:  # FCEQ
            self.reads_clip = True
            vi_write(1, f"(s.clip == {lo & 0xFFFFFF:#x}u) ? 1 : 0", False)
        elif op == 0x1C:  # FCGET
            self.reads_clip = True
            vi_write(vit, "static_cast<int32_t>(s.clip & 0x0FFFu)", False)
        elif op == 0x20:  # B
            self.branch = ("B", None, (self.pc + 8 + imm11 * 8) & 0x3FFF)
        elif op == 0x24:  # JR
            self.branch = ("JR", None, f"(static_cast<uint32_t>(static_cast<uint16_t>({RB(vis)})) * 8u) & 0x3FFFu")
        elif op in (0x28, 0x29, 0x2C, 0x2D, 0x2E, 0x2F):
            tgt = (self.pc + 8 + imm11 * 8) & 0x3FFF
            a = f"static_cast<int16_t>({RB(vis)})"
            b = f"static_cast<int16_t>({RB(vit)})"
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
                    self.vf_write_lower(ft, dest, vf(fs))
                elif f2 == 0x31:  # MR32
                    self.vf_write_lower(ft, dest, f"_mm_shuffle_ps({vf(fs)}, {vf(fs)}, _MM_SHUFFLE(0, 3, 2, 1))")
                elif f2 == 0x34:  # LQI
                    self.code.append(f"const uint8_t *lqp = x.mem + ((static_cast<uint32_t>(static_cast<uint16_t>({VI(vis)})) * 16u) & x.memMask);")
                    self.vf_write_lower(ft, dest, "LDQ(lqp)")
                    vi_write(vis, f"static_cast<int16_t>({VI(vis)} + 1)", True)
                elif f2 == 0x35:  # SQI
                    self.code.append(f"uint8_t *sqp = x.mem + ((static_cast<uint32_t>(static_cast<uint16_t>({VI(vit)})) * 16u) & x.memMask);")
                    self.store(dest, vf(fs))
                    vi_write(vit, f"static_cast<int16_t>({VI(vit)} + 1)", True)
                elif f2 == 0x38:  # DIV
                    fsf, ftf = (lo >> 21) & 3, (lo >> 23) & 3
                    self.code.append(f"const float divr = DIVQ(N(LANE<{fsf}>({vf(fs)})), N(LANE<{ftf}>({vf(ft)})));")
                    self.div = True
                elif f2 == 0x3B:  # WAITQ
                    self.waitq = True
                elif f2 == 0x3D:  # MFIR
                    self.vf_write_lower(ft, dest, f"_mm_castsi128_ps(_mm_set1_epi32(static_cast<int16_t>({VI(vis)} & 0xFFFF)))")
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
            out.append(ind + "WAITQ();")
        if self.reads_q:
            out.append(ind + "TICKQ();")
            out.append(ind + "const float qv = q;")
        if self.reads_clip:
            out.append(ind + "x.tickClip(cyc);")
        if getattr(self, "div", False):
            out.append(ind + "WAITQ();")
        for l in self.code:
            out.append(ind + l)
        if getattr(self, "div", False):
            out.append(ind + "qPend = divr; qReady = cyc + 7u; qValid = true;")
        # upper VF result first, lower may not overwrite the same register
        for l in self.commit:
            out.append(ind + l)
        if self.lower_vf:
            reg, m = self.lower_vf
            if reg != self.upper_vf:
                out.append(ind + (f"{vf(reg)} = l;" if m == 15 else f"{vf(reg)} = _mm_blend_ps({vf(reg)}, l, {m});"))
            else:
                out.append(ind + "(void)l;")
        if self.delay_vi:
            # old value for a branch in the next pair
            out.append(ind + f"bkReg = {self.delay_vi}; bkVal = bk_old;")
        else:
            out.append(ind + "bkReg = -1;")
        out.append(ind + "++cyc;")

    def emit_with_backup(self, out, ind):
        if self.delay_vi:
            out.append(ind + f"const int32_t bk_old = i{self.delay_vi};")
        self.emit(out, ind)


def float_lit(bits):
    return f"BTOF(static_cast<int32_t>({bits:#010x}u))"


# ----------------------------------------------------------------------------- program

def jr_targets(pairs):
    """Where the program's JRs can go. The game's programs only load return addresses with IADDIU from VI0,
    so the targets are constants; if one is set any other way, every pair stays a possible target. A target
    that is not listed leaves the native code and goes on in the interpreter."""
    jrs = [p for p in pairs.values() if p.branch and p.branch[0] == "JR"]
    out = set()
    for reg in {(p.lo >> 11) & 0xF for p in jrs}:
        for p in pairs.values():
            if f"i{reg} = nv{reg};" not in p.commit:
                continue
            if p.lo >> 25 != 0x08 or (p.lo >> 11) & 0xF:
                return sorted(pairs)
            out.add((((p.lo & 0x7FF) | ((p.lo >> 10) & 0x7800)) * 8) & 0x3FFF)
    return sorted(out & set(pairs))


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

    vfs = sorted(set().union(*(p.vfs for p in pairs.values())) - {0})
    vis = sorted(set().union(*(p.vis for p in pairs.values())) - {0})
    # A runaway program is only possible through a jump back or a computed one: count there.
    heads = {p.branch[2] for p in pairs.values() if p.branch and p.branch[0] != "JR" and p.branch[2] <= p.pc}
    jr = jr_targets(pairs)
    heads |= set(jr)
    guard = lambda pc: "        if (budget-- == 0) { s.pc = %#x; goto leave; }" % pc if pc in heads else "        ;"
    out = [f"static bool {name}(Vu1AotCtx &x)", "{", "    VU1State &s = x.s;",
           "    bool ended = false, qValid = false;", "    uint64_t cyc = 0, qReady = 0;", "    uint32_t budget = 1000000u;",
           "    float q = s.q, qPend = 0.0f, ireg = s.i;", "    int bkReg = -1;", "    int32_t bkVal = 0;",
           "    const __m128 f0 = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);", "    __m128 acc = _mm_loadu_ps(s.acc);"]
    out += [f"    __m128 f{r} = _mm_loadu_ps(s.vf[{r}]);" for r in vfs]
    out += [f"    int32_t i{r} = s.vi[{r}];" for r in vis]
    out += ["    (void)bkReg; (void)bkVal; (void)ireg; (void)f0;", f"    goto L_{entry:04x};"]
    labels = sorted(pairs)
    for pc in labels:
        p = pairs[pc]
        out.append(f"L_{pc:04x}:")
        out.append("    {")
        out.append(guard(pc))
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
                out.append(f"    goto L_{fall:04x};" if fall in pairs else f"    s.pc = {fall:#x}; goto leave;")
            elif kind == "JR":
                out.append(f"    switch (jr_{pc:04x})")
                out.append("    {")
                for t in jr:
                    out.append(f"    case {t:#x}: goto L_{t:04x};")
                out.append(f"    default: ps2xVu1DumpNoteJr(jr_{pc:04x}); s.pc = jr_{pc:04x}; goto leave;")
                out.append("    }")
        elif p.ebit:
            out.append(f"    // E bit: delay slot {nxt:#x} then end")
            out.append("    {")
            pairs[nxt].emit_with_backup(out, "        ")
            out.append("    }")
            out.append(f"    s.pc = {(nxt + 8) & 0x3FFF:#x};")
            out.append("    ended = true;")
            out.append("    goto leave;")
        else:
            if nxt in pairs:
                out.append(f"    goto L_{nxt:04x};")
            else:
                out.append(f"    s.pc = {nxt:#x}; goto leave;")
    out.append("leave:")
    out += [f"    _mm_storeu_ps(s.vf[{r}], f{r});" for r in vfs]
    out += [f"    s.vi[{r}] = i{r};" for r in vis]
    out += ["    _mm_storeu_ps(s.acc, acc);", "    s.q = qValid ? qPend : q;", "    s.i = ireg;", "    x.cyc = cyc;",
            "    return ended;", "}"]

    # branch condition / JR target must be computed inside the branch pair before its writes.
    text = "\n".join(out)
    for pc in labels:
        p = pairs[pc]
        if not p.branch:
            continue
        kind, cond, tgt = p.branch
        head = f"L_{pc:04x}:\n    {{\n{guard(pc)}\n"
        if kind == "BC":
            decl = f"L_{pc:04x}:\n    bool br_{pc:04x};\n    {{\n{guard(pc)}\n        br_{pc:04x} = {cond};\n"
        elif kind == "JR":
            decl = f"L_{pc:04x}:\n    uint32_t jr_{pc:04x};\n    {{\n{guard(pc)}\n        jr_{pc:04x} = {tgt};\n"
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
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <smmintrin.h>

#define TICKQ() do { if (qValid && cyc >= qReady) { q = qPend; qValid = false; } } while (0)
#define WAITQ() do { if (qValid) { if (cyc < qReady) cyc = qReady; q = qPend; qValid = false; } } while (0)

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
    // operand clamp for all four lanes: infinities and NaNs become the largest number of the same sign
    inline __m128 CL(__m128 v)
    {
        const __m128i b = _mm_min_epi32(_mm_castps_si128(v), _mm_set1_epi32(0x7F7FFFFF));
        return _mm_castsi128_ps(_mm_min_epu32(b, _mm_set1_epi32(static_cast<int32_t>(0xFF7FFFFFu))));
    }
    // CL, and denormals become zero of the same sign: N() for all four lanes
    inline __m128 NV(__m128 v)
    {
        const __m128i b = _mm_castps_si128(CL(v));
        const __m128i exponent = _mm_and_si128(b, _mm_set1_epi32(0x7F800000));
        const __m128i zero = _mm_cmpeq_epi32(exponent, _mm_setzero_si128());
        return _mm_castsi128_ps(_mm_andnot_si128(_mm_and_si128(zero, _mm_set1_epi32(0x7FFFFFFF)), b));
    }
    template <int C> inline __m128 SPLAT(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(C, C, C, C)); }
    template <int C> inline float LANE(__m128 v) { return _mm_cvtss_f32(SPLAT<C>(v)); }
    inline __m128 LDQ(const uint8_t *p) { return _mm_loadu_ps(reinterpret_cast<const float *>(p)); }
    inline void STQ(uint8_t *p, __m128 v) { _mm_storeu_ps(reinterpret_cast<float *>(p), v); }
    // float to fixed point, too large values stop at the ends of the range (the scale is a power of two, so exact)
    inline __m128 FTOI4(__m128 v, float scale)
    {
        const __m128 scaled = _mm_mul_ps(v, _mm_set1_ps(scale));
        const __m128i tooLarge = _mm_castps_si128(_mm_cmpge_ps(scaled, _mm_set1_ps(2147483648.0f)));
        return _mm_castsi128_ps(_mm_xor_si128(_mm_cvttps_epi32(scaled), tooLarge));
    }
    inline uint32_t LDU(const uint8_t *p, int c) { uint32_t v; std::memcpy(&v, p + c * 4, 4); return v; }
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
    // x, y, z of v against +w and -w: bits +x -x +y -y +z -z
    inline uint32_t CLIPF(__m128 v, __m128 w)
    {
        const __m128i wBits = _mm_shuffle_epi32(_mm_castps_si128(w), _MM_SHUFFLE(3, 3, 3, 3));
        const __m128i tiny = _mm_cmpeq_epi32(_mm_and_si128(wBits, _mm_set1_epi32(0x7F800000)), _mm_setzero_si128());
        const __m128i limit = _mm_blendv_epi8(_mm_and_si128(wBits, _mm_set1_epi32(0x7FFFFFFF)), _mm_set1_epi32(0x007FFFFF), tiny);
        const __m128i bits = _mm_castps_si128(v);
        const __m128i above = _mm_cmpgt_epi32(bits, limit);
        const __m128i below = _mm_cmpgt_epi32(_mm_xor_si128(bits, _mm_set1_epi32(static_cast<int32_t>(0x80000000u))), limit);
        const int xy = _mm_movemask_ps(_mm_castsi128_ps(_mm_unpacklo_epi32(above, below)));
        const int z = _mm_movemask_ps(_mm_castsi128_ps(_mm_unpackhi_epi32(above, below))) & 3;
        return static_cast<uint32_t>(xy | (z << 4));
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
    // CLIP flags: visible 4 pairs after issue (a ring, oldest at clipHead)
    uint32_t workingClip = 0;
    uint32_t clipHead = 0, clipN = 0;
    uint64_t clipReady[8]{};
    uint32_t clipVal[8]{};

    void clipPush(uint32_t flags, uint64_t now)
    {
        workingClip = ((workingClip << 6) | (flags & 0x3Fu)) & 0xFFFFFFu;
        if (clipN == 8u)
            clipPop();
        const uint32_t at = (clipHead + clipN) & 7u;
        clipReady[at] = now + 4u;
        clipVal[at] = workingClip;
        ++clipN;
    }
    void clipPop()
    {
        s.clip = clipVal[clipHead];
        clipHead = (clipHead + 1u) & 7u;
        --clipN;
    }
    void tickClip(uint64_t now)
    {
        while (clipN != 0u && clipReady[clipHead] <= now)
            clipPop();
    }
    void xgkick(uint32_t qwordAddress);
    void finish()
    {
        while (clipN != 0u)
            clipPop();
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
        // like the VU: round toward zero, tiny results and denormal operands are zero (the vector code counts on it)
        const unsigned int previous = _mm_getcsr();
        _mm_setcsr(0xFFC0u);
        const bool done = prog->fn(x);
        _mm_setcsr(previous);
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
