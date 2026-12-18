#!/usr/bin/env python3
"""The static recompiler (docs/decisions.md, ADR 1): the game's EE code -> C++, from the user's disc.

usage: recomp.py <iso> <out dir> [image ...]     (images: core front level00..level26, default all)
       recomp.py <iso> --check [image ...]       (discovery only: counts, compared with Ghidra's lists in work/decomp)

For each image it writes <out>/<image>/{decls.h, fn_NN.cpp, image.cpp}, and <out>/images.cpp (the registration of
all the generated images). Nothing generated goes into the repository.

Discovery: the functions start at the image's entry, at every `jal` target, at every code address built by
`lui`+`addiu`/`ori` and at every code address stored in the data (except jump-table entries), and at the target
of every branch that leaves its function (splitting a function is always safe: the registers live in the context,
a split is one more tail call). A function runs to the next one; falling off its end is a tail call to it.
"""
import hashlib
import io
import os
import struct
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "codegen"))
sys.path.append(os.path.join(HERE, "..", "..", "engine", "tools", "codegen"))  # (vu2cpp.py, vu2cpp_fast.py, r5900dis.py: the engine's)
import images  # noqa: E402
import mips  # noqa: E402

import r5900dis  # noqa: E402 (the comments: the instruction as the disassembler writes it)
import vu2cpp  # noqa: E402
import vu2cpp_fast  # noqa: E402

vu2cpp.CYCLES = True  # (RAC2's VUs count cycles: engine/docs/shared-code.md)

FUNCS_PER_FILE = 400


# --------------------------------------------------------------------------------------------------------------
# decoding helpers

class Code:
    """The own code of an image as instructions."""

    def __init__(self, im):
        self.im = im
        self.ins = {}
        for s in im.code_segments():
            n = len(s.data) // 4
            for k, w in enumerate(struct.unpack_from("<%dI" % n, s.data, 0)):
                self.ins[s.addr + 4 * k] = mips.Insn(s.addr + 4 * k, w)
        self.lo, self.hi = im.text_range()

    def own(self, a):
        return a in self.ins


def jal_targets(code):
    return {i.jump_target for i in code.ins.values() if i.name == "JAL"}


def lui_pairs(code, want):
    """Addresses built by lui rX,hi then addiu/ori rY,rX,lo within the next 64 instructions (until rX is written
    again: a callee-saved register keeps its lui across a function's body), for which want(a)."""
    out = set()
    for pc, i in code.ins.items():
        if i.name != "LUI" or i.rt == 0:
            continue
        r, hi = i.rt, i.imm << 16
        for k in range(1, 65):
            j = code.ins.get(pc + 4 * k)
            if j is None:
                break
            if j.name in ("ADDIU", "ORI") and j.rs == r:
                a = (hi + (j.simm if j.name == "ADDIU" else j.imm)) & 0xFFFFFFFF
                if a % 4 == 0 and want(a):
                    out.add(a)
            # the register redefined: stop
            if _writes(j) == r:
                break
    return out


def stored_lui_pairs(code, want):
    """Code addresses built by lui / addiu (ori) and then stored (sw) within the next 8 instructions: a continuation
    the game jumps to later (lw rX, ...; jr rX), which may lie inside a function -- an entry point all the same."""
    out = set()
    for pc, i in code.ins.items():
        if i.name != "LUI" or i.rt == 0:
            continue
        j = code.ins.get(pc + 4)
        if j is None or j.name not in ("ADDIU", "ORI") or j.rs != i.rt:
            continue
        a = ((i.imm << 16) + (j.simm if j.name == "ADDIU" else j.imm)) & 0xFFFFFFFF
        if a % 4 != 0 or not want(a):
            continue
        for k in range(2, 10):
            m = code.ins.get(pc + 4 * k)
            if m is None:
                break
            if m.name == "SW" and m.rt == j.rt:
                out.add(a)
                break
            if _writes(m) == j.rt:
                break
    return out


def _writes(j):
    """The GPR an instruction writes (0: none)."""
    if j.name in ("LUI", "ADDIU", "ORI", "ADDI", "DADDIU", "ANDI", "XORI", "SLTI", "SLTIU") or j.name in mips.LOADS:
        return j.rt
    if j.op in (0, 0x1C) and j.name not in ("JR", "SYSCALL", "BREAK", "SYNC", "MTHI", "MTLO", "MTSA", "DIV", "DIVU"):
        return j.rd
    if j.name in ("MFC1", "CFC1", "MFC0"):
        return j.rt
    return 0


def _def_before(code, pc, reg, limit=24):
    """The last instruction before pc that writes reg (looking back at most `limit` instructions)."""
    for k in range(1, limit + 1):
        j = code.ins.get(pc - 4 * k)
        if j is None:
            return None
        if _writes(j) == reg:
            return j
    return None


def _const(code, pc, reg, depth=0):
    if reg == 0:
        return 0
    if depth > 4:
        return None
    j = _def_before(code, pc, reg)
    if j is None:
        return None
    if j.name == "LUI":
        return (j.imm << 16) & 0xFFFFFFFF
    if j.name in ("ADDIU", "DADDIU"):
        b = _const(code, j.pc, j.rs, depth + 1)
        return None if b is None else (b + j.simm) & 0xFFFFFFFF
    if j.name == "ORI":
        b = _const(code, j.pc, j.rs, depth + 1)
        return None if b is None else b | j.imm
    return None


def jump_tables(code):
    """jr sites -> their table's (word address, target)s. The game's compiler (ee-gcc) writes
         sltiu v0, rI, N; beq v0, zero, default; lui v0, %hi(T); sll rI, rI, 2; addiu v0, v0, %lo(T);
         addu rI, rI, v0; lw rX, 0(rI); jr rX
       the table base is found by following the registers back (lui / addiu / addu), its size from the
       sltiu bound when there is one, else the words that point into the code near the jr."""
    out = {}
    for pc, i in code.ins.items():
        if i.name != "JR" or i.rs == 31:
            continue
        lw = _def_before(code, pc, i.rs)
        if lw is None or lw.name != "LW":
            continue
        base = _const(code, lw.pc, lw.rs)
        if base is None:
            ad = _def_before(code, lw.pc, lw.rs)
            if ad is not None and ad.name in ("ADDU", "DADDU"):
                for r in (ad.rs, ad.rt):
                    b = _const(code, ad.pc, r)
                    if b is not None and b != 0:
                        base = b
                        break
        if base is None:
            continue
        base = (base + lw.simm) & 0xFFFFFFFF
        bound = None
        for k in range(1, 24):
            j = code.ins.get(pc - 4 * k)
            if j is None:
                break
            if j.name == "SLTIU":
                bound = j.imm
                break
        targets = []
        n = bound if bound is not None else 4096
        for e in range(n):
            w = code.im.word(base + 4 * e)
            if w is None or not code.own(w):
                break
            if bound is None and abs(w - pc) > 0x8000:
                break
            targets.append((base + 4 * e, w))
        if targets:
            out[pc] = targets
    return out


def computed_jumps(code):
    """Every instruction a computed jump into an unrolled run can land on. The game's hand-written VU0 code does
         lui t0, %hi(RUN); addiu t0, t0, %lo(RUN); add t1, t0, rN; jr t1
       (a Duff's device: rN skips the first steps of RUN); RUN goes on to the next jr / j (its delay slot
       included), any instruction of it a target."""
    out = set()
    for pc, i in code.ins.items():
        if i.name != "JR" or i.rs == 31:
            continue
        ad = _def_before(code, pc, i.rs)
        if ad is None or ad.name not in ("ADD", "ADDU", "DADD", "DADDU"):
            continue
        base = None
        for r in (ad.rs, ad.rt):
            b = _const(code, ad.pc, r)
            if b is not None and b != 0 and code.own(b):
                base = b
                break
        if base is None:
            continue
        a = base
        while a in code.ins:
            out.add(a)
            j = code.ins[a]
            if j.name in ("JR", "J", "JALR"):
                break
            a += 4
    return out


def data_pointers(im, want, skip):
    """Words in the image's own data segments that point at code (want(a)), except the addresses in skip."""
    out = set()
    for s in im.segments:
        if s.code:
            continue
        n = len(s.data) // 4
        for k, w in enumerate(struct.unpack_from("<%dI" % n, s.data, 0)):
            if w % 4 == 0 and want(w) and (s.addr + 4 * k) not in skip:
                out.add(w)
    return out


# --------------------------------------------------------------------------------------------------------------
# discovery

class Function:
    def __init__(self, start, end):
        self.start, self.end = start, end

    def __contains__(self, a):
        return self.start <= a < self.end


def discover(code, extra_seeds=()):
    tables = jump_tables(code)
    table_words = {wa for t in tables.values() for wa, _ in t}
    table_targets = {w for t in tables.values() for _, w in t}
    # every address a branch, a jump or a jump table reaches
    reached = set(table_targets)
    for i in code.ins.values():
        if i.is_branch and not i.links:
            reached.add(i.branch_target)
        elif i.name == "J":
            reached.add(i.jump_target)

    def after_end(a):
        """a follows the end of a function: (nop padding, then) the delay slot of a jr / j / b."""
        p = a - 4
        while p >= code.lo and code.ins[p].name == "NOP" and code.ins.get(p - 4) is not None \
                and not code.ins[p - 4].has_delay:
            p -= 4
        if p < code.lo:
            return True
        j = code.ins.get(p - 4)
        return j is not None and j.has_delay and j.ends_flow

    def after_stack_restore(a):
        """a follows (nop padding and) a stray addiu sp,sp,+n: the game's compiler leaves one after some
        functions' jr ra and its delay slot."""
        p = a - 4
        while code.ins.get(p) is not None and code.ins[p].name == "NOP":
            p -= 4
        j = code.ins.get(p)
        return j is not None and j.name == "ADDIU" and j.rs == 29 and j.rt == 29 and j.simm > 0

    def plausible(a):  # a weak seed (a data word, a lui pair): where a function can start
        if a in reached:
            return False
        i = code.ins[a]
        return after_end(a) or after_stack_restore(a) or (i.name == "JR" and i.rs == 31) or \
            (i.name in ("ADDIU", "DADDIU") and i.rs == 29 and i.rt == 29 and i.simm < 0)

    seeds = {code.im.entry} if code.own(code.im.entry) else set()
    seeds |= {a for a in jal_targets(code) if code.own(a)}
    seeds |= {a for a in lui_pairs(code, code.own) if a not in table_targets and plausible(a)}
    seeds |= {a for a in stored_lui_pairs(code, code.own) if a not in table_targets}
    seeds |= {a for a in data_pointers(code.im, code.own, table_words) - table_targets if plausible(a)}
    seeds |= {a for a in extra_seeds if code.own(a)}
    seeds |= computed_jumps(code)
    seeds.add(code.lo)
    # code after the end of a function that nothing branches to: a function reached through a pointer
    for i in code.ins.values():
        if i.has_delay and i.ends_flow:
            a = i.pc + 8
            while a in code.ins and code.ins[a].name == "NOP":
                a += 4
            if a in code.ins and a not in reached:
                seeds.add(a)
    while True:
        order = sorted(seeds)
        nxt = {a: (order[k + 1] if k + 1 < len(order) else code.hi) for k, a in enumerate(order)}
        new = set()
        fstart = None
        k = 0
        for pc in range(code.lo, code.hi, 4):
            if k < len(order) and order[k] == pc:
                fstart = pc
                k += 1
            i = code.ins.get(pc)
            if i is None or fstart is None:
                continue
            t = None
            if i.is_branch:
                t = i.branch_target
            elif i.name == "J":
                t = i.jump_target
            if t is not None and code.own(t) and not (fstart <= t < nxt[fstart]) and t not in seeds:
                new.add(t)
            # (a branch or a call whose delay slot starts the next function: the slot runs here, with the branch, and
            # the way on is the word after it -- a function too, or the next function's would run the slot again)
            if (i.has_delay and not i.ends_flow and pc + 4 in seeds and pc + 8 in code.ins and pc + 8 not in seeds
                    and code.own(pc + 8)):
                new.add(pc + 8)
        if not new:
            break
        seeds |= new
    order = sorted(seeds)
    funcs = [Function(a, order[k + 1] if k + 1 < len(order) else code.hi) for k, a in enumerate(order)]
    return funcs, tables


# --------------------------------------------------------------------------------------------------------------
# emission

FORM_DST = {"ADD", "ADDU", "SUB", "SUBU", "AND", "OR", "XOR", "NOR", "SLT", "SLTU", "DADD", "DADDU", "DSUB", "DSUBU",
            "MOVZ", "MOVN", "MULT", "MULTU", "MULT1", "MULTU1", "MADD", "MADDU", "MADD1", "MADDU1",
            "PADDW", "PSUBW", "PCGTW", "PMAXW", "PMINW", "PADDH", "PSUBH", "PCGTH", "PMAXH", "PMINH", "PADDB", "PSUBB",
            "PSUBSB", "PADDUB", "PADDUW", "PCEQW", "PEXTLW", "PEXTUW", "PPACW", "PEXTLH", "PEXTUH", "PPACH", "PEXTLB",
            "PEXTUB", "PPACB", "PEXT5", "PCPYLD", "PCPYUD", "PAND", "POR", "PXOR", "PNOR", "PROT3W", "PEXEW", "PEXCH",
            "PCPYH", "PMULTH", "PMULTUW", "PMFHL_SH", "PMFHL_LW", "PMFHL_UW", "QFSRV", "PLZCW"}
FORM_DTSA = {"SLL", "SRL", "SRA", "DSLL", "DSRL", "DSRA", "DSLL32", "DSRL32", "DSRA32",
             "PSLLH", "PSRLH", "PSRAH", "PSLLW", "PSRLW", "PSRAW"}
FORM_DTS = {"SLLV", "SRLV", "SRAV", "DSLLV", "DSRLV", "DSRAV"}
FORM_ST = {"DIV", "DIVU", "DIV1", "DIVU1"}
FORM_D = {"MFHI", "MFLO", "MFHI1", "MFLO1", "MFSA"}
FORM_S = {"MTHI", "MTLO", "MTHI1", "MTLO1", "MTSA"}
FORM_TSI = {"ADDI", "ADDIU", "SLTI", "SLTIU", "DADDI", "DADDIU", "LB", "LBU", "LH", "LHU", "LW", "LWU", "LD", "LQ",
            "SB", "SH", "SW", "SD", "SQ", "LWL", "LWR", "LDL", "LDR", "SWL", "SWR", "SDL", "SDR", "LWC1", "SWC1",
            "LQC2", "SQC2"}
FORM_TSU = {"ANDI", "ORI", "XORI"}
FORM_SU = {"MTSAB", "MTSAH"}
FORM_TF = {"MFC1", "MTC1", "CFC1", "CTC1", "MFC0", "MTC0"}
FORM_FFF = {"ADD_S", "SUB_S", "MUL_S", "DIV_S", "SQRT_S", "RSQRT_S", "ABS_S", "MOV_S", "NEG_S", "ADDA_S", "SUBA_S",
            "MULA_S", "MADD_S", "MSUB_S", "MADDA_S", "MSUBA_S", "CVT_W_S", "CVT_S_W", "MAX_S", "MIN_S", "C_F_S",
            "C_EQ_S", "C_LT_S", "C_LE_S"}
NOOPS = {"NOP", "SYNC", "CACHE", "PREF", "EI", "DI", "TEQ", "TNE", "TGE", "TGEU", "TLT", "TLTU", "TEQI", "TNEI",
         "TGEI", "TGEIU", "TLTI", "TLTIU"}

COND = {
    "BEQ": "B_EQ(c, {rs}, {rt})", "BEQL": "B_EQ(c, {rs}, {rt})", "BNE": "B_NE(c, {rs}, {rt})",
    "BNEL": "B_NE(c, {rs}, {rt})", "BLEZ": "B_LEZ(c, {rs})", "BLEZL": "B_LEZ(c, {rs})", "BGTZ": "B_GTZ(c, {rs})",
    "BGTZL": "B_GTZ(c, {rs})", "BLTZ": "B_LTZ(c, {rs})", "BLTZL": "B_LTZ(c, {rs})", "BGEZ": "B_GEZ(c, {rs})",
    "BGEZL": "B_GEZ(c, {rs})", "BLTZAL": "B_LTZ(c, {rs})", "BGEZAL": "B_GEZ(c, {rs})", "BLTZALL": "B_LTZ(c, {rs})",
    "BGEZALL": "B_GEZ(c, {rs})", "BC1F": "!B_C1(c)", "BC1T": "B_C1(c)", "BC1FL": "!B_C1(c)", "BC1TL": "B_C1(c)",
    "BC0F": "!B_C0(c)", "BC0T": "B_C0(c)", "BC0FL": "!B_C0(c)", "BC0TL": "B_C0(c)",
}


def comment(i):
    try:
        mn, ops = r5900dis.text(i.w, i.pc)
    except Exception:  # noqa: BLE001
        return ""
    return "  // %08x %s %s" % (i.pc, mn, ops)


def simple(i):
    """One instruction without control flow -> a C++ statement."""
    n = i.name
    if n in NOOPS:
        return ";"
    if n in FORM_DST:
        return "I_%s(c, %d, %d, %d);" % (n, i.rd, i.rs, i.rt)
    if n in FORM_DTSA:
        return "I_%s(c, %d, %d, %d);" % (n, i.rd, i.rt, i.sa)
    if n in FORM_DTS:
        return "I_%s(c, %d, %d, %d);" % (n, i.rd, i.rt, i.rs)
    if n in FORM_ST:
        return "I_%s(c, %d, %d);" % (n, i.rs, i.rt)
    if n in FORM_D:
        return "I_%s(c, %d);" % (n, i.rd)
    if n in FORM_S:
        return "I_%s(c, %d);" % (n, i.rs)
    if n in FORM_TSI:
        return "I_%s(c, %d, %d, %d);" % (n, i.rt, i.rs, i.simm)
    if n in FORM_TSU:
        return "I_%s(c, %d, %d, 0x%xu);" % (n, i.rt, i.rs, i.imm)
    if n in FORM_SU:
        return "I_%s(c, %d, 0x%xu);" % (n, i.rs, i.imm)
    if n == "LUI":
        return "I_LUI(c, %d, 0x%xu);" % (i.rt, i.imm)
    if n in FORM_TF:
        return "I_%s(c, %d, %d);" % (n, i.rt, i.rd)
    if n in FORM_FFF:
        return "I_%s(c, %d, %d, %d);" % (n, i.sa, i.rd, i.rt)
    if n == "SYSCALL":
        return "rc::syscall(c, 0x%08xu);" % i.pc
    if n == "BREAK":
        return "rc::brk(c, 0x%08xu, 0x%xu);" % (i.pc, (i.w >> 6) & 0xFFFFF)
    if n == "COP2":
        inline = cop2_inline(i.w)
        if inline is not None:
            return inline
        return "rc::cop2(c, 0x%08xu);" % i.w
    if n == "VCALLMS":
        return "rc::vcallms(c, 0x%xu);" % ((i.w >> 6) & 0x7FFF)
    if n == "VCALLMSR":
        return "rc::vcallmsr(c);"
    return 'rc::bad(c, 0x%08xu, 0x%08xu, "%s");' % (i.pc, i.w, n)


def load_overrides():
    """overrides.txt: `<image> <address>` (that function), `same <image> <address>` (every function, in any image, whose
    code is the same as that one's, word for word: the engine's code each level's overlay links again)"""
    out, same = set(), []
    p = os.path.join(HERE, "overrides.txt")
    if os.path.exists(p):
        for line in open(p):
            f = line.split("#")[0].split()
            if len(f) == 2:
                out.add((f[0], int(f[1], 0)))
            elif len(f) == 3 and f[0] == "same":
                same.append((f[1], int(f[2], 0)))
    return out, same


OVERRIDES, SAME = load_overrides()


def fn_words(code, f):
    return tuple(code.ins[a].w if a in code.ins else None for a in range(f.start, f.end, 4))


def same_refs(iso, ims):
    """SAME's functions: (image, address, their words), from their own images"""
    refs = []
    for n, a in SAME:
        im = ims.get(n) or images.load(iso, [n])[0]
        code = Code(im)
        funcs, _ = discover(code, seeds_file(n))
        f = next((f for f in funcs if f.start == a), None)
        if f is None:
            raise SystemExit("recomp: overrides.txt: no function at %s 0x%08x" % (n, a))
        refs.append((n, a, fn_words(code, f)))
    return refs


def same_matches(code, funcs, refs):
    """this image's functions with the same code as a SAME one: (its image, its address, this image's address)"""
    out = []
    for f in funcs:
        w = None
        for n, a, words in refs:
            if f.end - f.start == 4 * len(words):
                w = w or fn_words(code, f)
                if w == words:
                    out.append((n, a, f.start))
    return out


class Emitter:
    def __init__(self, code, funcs, tables, ns, core_ns, core_funcs, own_overrides=()):
        self.code, self.funcs, self.tables, self.ns = code, funcs, tables, ns
        self.own_overrides = set(own_overrides)  # (this image's functions replaced: SAME's)
        self.image = code.im.name
        self.starts = {f.start for f in funcs}
        self.core_ns, self.core_funcs = core_ns, core_funcs
        self.unknown_calls = set()
        self.bad = defaultdict(int)

    def callee(self, t):
        """A direct call's C++ (as an expression without `c`): own function, resident one, or the dispatch."""
        if (self.image, t) in OVERRIDES or ("core", t) in OVERRIDES or t in self.own_overrides:
            return None
        if t in self.starts:
            return "f_%08x" % t
        if self.core_funcs is not None and t in self.core_funcs:
            return "%s::f_%08x" % (self.core_ns, t)
        if not self.code.im.is_own_code(t):
            self.unknown_calls.add(t)
        return None

    def call_stmt(self, t):
        f = self.callee(t)
        return ("%s(c);" % f) if f else ("rc::call(c, 0x%08xu);" % t)

    def tail_stmt(self, t):
        f = self.callee(t)
        if f:
            return "RC_TAIL return %s(c);" % f
        return "RC_TAIL return rc::lookup(0x%08xu)(c);" % t

    def function(self, f):
        code = self.code
        out = []
        labels = set()
        indirect = False
        for pc in range(f.start, f.end, 4):
            i = code.ins[pc]
            if i.is_branch and not i.links and i.branch_target in f:
                labels.add(i.branch_target)
            elif i.name == "J" and i.jump_target in f:
                labels.add(i.jump_target)
            elif i.name == "JR" and i.rs != 31:
                indirect = True
                for _, t in self.tables.get(pc, ()):
                    if t in f:
                        labels.add(t)
            if i.has_delay and (pc + 4) in labels:
                labels.add(pc + 8)
        # (a delay slot that is also a branch target: after the branch, `goto` past it)
        for pc in list(labels):
            j = code.ins.get(pc - 4)
            if j is not None and j.has_delay and (pc - 4) >= f.start:
                labels.add(pc + 4)
        hooks = getattr(code.im, "hooks", {})
        out.append("void f_%08x(Ctx& c) {" % f.start)
        if indirect:
            out.append("    const uint32_t ra0 = W(c, 31);")
        out.append("    bool br = false; (void)br;")
        pc = f.start
        while pc < f.end:
            i = code.ins[pc]
            if pc in labels:
                out.append("L_%08x:;" % pc)
            if pc in hooks:  # (fixes.py: a host call first)
                out.append("    " + hooks[pc])
            if not i.has_delay:
                out.append("    " + simple(i) + comment(i))
                pc += 4
                continue
            ds_pc = pc + 4
            ds = code.ins.get(ds_pc)
            if ds is None or ds_pc >= f.end + 4:
                out.append('    rc::bad(c, 0x%08xu, 0x%08xu, "delay slot past the code");' % (pc, i.w))
                pc += 4
                continue
            if ds.has_delay:
                ds_code = 'rc::bad(c, 0x%08xu, 0x%08xu, "branch in a delay slot");' % (ds.pc, ds.w)
                self.bad["branch in delay slot"] += 1
            else:
                ds_code = simple(ds)
            out.extend("    " + s for s in self.control(f, i, ds_code, comment(i) + " /" + comment(ds).strip("/ ")))
            if ds_pc in labels:
                if not i.ends_flow:
                    out.append("    goto L_%08x;" % (pc + 8))
                out.append("L_%08x:;" % ds_pc)
                out.append("    " + ds_code + comment(ds))
            pc += 8
        if pc > f.end:  # (the last word a branch: its delay slot is the next function's first word, already run here;
            # discover() makes the word after it a function)
            out.append("    " + self.tail_stmt(pc))
            if pc not in self.starts and not code.ins[f.end - 4].ends_flow:
                self.bad["no function after a delay slot"] += 1
        else:
            out.append("    " + self.tail_stmt(f.end) if f.end in self.starts else
                       '    rc::bad(c, 0x%08xu, 0, "fell off the end of the code");' % f.end)
        out.append("}")
        return out

    def target(self, f, t):
        if t in f:
            return "goto L_%08x;" % t
        return self.tail_stmt(t)

    def control(self, f, i, ds, cm):
        n, pc = i.name, i.pc
        if n == "J":
            return [ds + cm, self.target(f, i.jump_target)]
        if n == "JAL":
            return ["setw(c, 31, 0x%08xu);" % (pc + 8) + cm, ds, self.call_stmt(i.jump_target)]
        if n == "JR":
            if i.rs == 31:
                return [ds + cm, "return;"]
            cases = []
            for _, t in self.tables.get(pc, ()):
                if t in f and t not in [x for x, _ in cases]:
                    cases.append((t, "goto L_%08x;" % t))
            lines = ["{ const uint32_t t = W(c, %d);" % i.rs + cm, "  " + ds]
            if cases:
                lines.append("  switch (t) {")
                lines += ["  case 0x%08xu: %s" % (t, s) for t, s in cases]
                lines.append("  default: break; }")
            lines += ["  if (t == ra0) return;", "  RC_TAIL return rc::lookup(t)(c); }"]
            return lines
        if n == "JALR":
            return ["{ const uint32_t t = W(c, %d); setw(c, %d, 0x%08xu);" % (i.rs, i.rd, pc + 8) + cm,
                    "  " + ds, "  rc::call(c, t); }"]
        # conditional branches
        cond = COND.get(n)
        if cond is None:
            self.bad[n] += 1
            return ['rc::bad(c, 0x%08xu, 0x%08xu, "%s");' % (pc, i.w, n) + cm, ds]
        cond = cond.format(rs=i.rs, rt=i.rt)
        t = i.branch_target
        link = ["setw(c, 31, 0x%08xu);" % (pc + 8)] if i.links else []
        go = self.call_stmt(t) if i.links else self.target(f, t)
        if i.likely:
            return ["if (%s) {" % cond + cm] + ["  " + s for s in link] + ["  " + ds, "  " + go, "}"]
        if i.always and not i.links:
            return [ds + cm, go]
        return ["br = %s;" % cond + cm] + link + [ds, "if (br) { %s }" % go]


# --------------------------------------------------------------------------------------------------------------
# images

def fnv1a64(b):
    h = 0xCBF29CE484222325
    for x in b:
        h = ((h ^ x) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def text_bytes(im):
    lo, hi = im.text_range()
    buf = bytearray(hi - lo)
    for s in im.code_segments():
        buf[s.addr - lo:s.end - lo] = getattr(s, "orig", s.data)  # (fixes.py: the disc's bytes)
    return bytes(buf)


def ghidra_starts(name):
    p = os.path.join(HERE, "..", "..", "work", "decomp", name, "functions.tsv")
    if not os.path.exists(p):
        return None
    out = set()
    for line in open(p):
        f = line.split("\t")
        if f and f[0] != "address":
            out.add(int(f[0], 16))
    return out


def seeds_file(name):
    p = os.path.join(HERE, "seeds", name + ".txt")
    out = set()
    if os.path.exists(p):
        for line in open(p):
            line = line.split("#")[0].strip()
            if line:
                out.add(int(line, 0))
    return out


def core_seeds_from(overlays, core_code):
    """The resident functions the overlays call or point at."""
    out = set()
    for im in overlays:
        oc = Code(im)
        out |= {a for a in jal_targets(oc) if core_code.own(a)}
        out |= lui_pairs(oc, core_code.own)
        out |= data_pointers(im, core_code.own, set())
    return out


class _Out(io.StringIO):
    """a generated file, written at close only when its text changed (an unchanged file keeps its date: no rebuild)"""

    def __init__(self, path):
        super().__init__()
        self.path = path

    def __exit__(self, *a):
        text = self.getvalue()
        try:
            with open(self.path) as f:
                same = f.read() == text
        except OSError:
            same = False
        if not same:
            with open(self.path, "w") as f:
                f.write(text)
        return super().__exit__(*a)


def write_image(out_dir, im, code, funcs, tables, core_funcs, own_overrides=()):
    ns = "img_" + im.name
    d = os.path.join(out_dir, im.name)
    os.makedirs(d, exist_ok=True)
    em = Emitter(code, funcs, tables, ns, "rac2::rc::img_core", core_funcs if im.name != "core" else None, own_overrides)
    with _Out(os.path.join(d, "decls.h")) as f:
        f.write("// generated by tools/recomp/recomp.py from the user's disc: not to be committed\n#pragma once\n")
        f.write("#include <runtime/recomp/rc_ops.h>\n")
        f.write("#include <runtime/vu/vu_native_fast.h>\n")
        if im.name != "core":
            f.write('#include "../core/decls.h"\n')
        f.write("namespace rac2::rc::%s {\n" % ns)
        for fn in funcs:
            f.write("void f_%08x(Ctx& c);\n" % fn.start)
        f.write("}\n")
    files = []
    for k in range(0, len(funcs), FUNCS_PER_FILE):
        name = "fn_%03d.cpp" % (k // FUNCS_PER_FILE)
        files.append(name)
        with _Out(os.path.join(d, name)) as f:
            f.write("// generated by tools/recomp/recomp.py from the user's disc: not to be committed\n")
            f.write('#include "decls.h"\nnamespace rac2::rc::%s {\n' % ns)
            for fn in funcs[k:k + FUNCS_PER_FILE]:
                f.write("\n".join(em.function(fn)) + "\n\n")
            f.write("}\n")
    lo, hi = im.text_range()
    with _Out(os.path.join(d, "image.cpp")) as f:
        f.write("// generated by tools/recomp/recomp.py from the user's disc: not to be committed\n")
        f.write('#include "decls.h"\nnamespace rac2::rc::%s {\nnamespace {\nconst FnEntry kFns[] = {\n' % ns)
        for fn in funcs:
            f.write("    {0x%08xu, f_%08x},\n" % (fn.start, fn.start))
        f.write("};\nconst ImageDesc kImage{\"%s\", 0x%08xu, 0x%08xu, 0x%016xull, kFns, %du};\n}  // namespace\n"
                % (im.name, lo, hi, fnv1a64(text_bytes(im)), len(funcs)))
        f.write("const ImageDesc* image() { return &kImage; }\n}\n")
    return files, em


def cop2_inline(w):
    """a macro-mode FMAC op (VADD ... VCLIP: the VU's upper instructions, which the interpreter runs alike in both modes) as C++
    on VU0's registers (engine/tools/codegen/vu2cpp.py's upper instruction, the code the VU ports are proved with); None: rc::cop2 runs it"""
    if os.environ.get("RAC2_RECOMP_COP2_CALLS"):  # testing: every COP2 op through rc::cop2 (the reference)
        return None
    rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
    if (w >> 25) & 0x7f == 0x24 and rs in (1, 5):  # QMFC2 / QMTC2 (as rc::cop2: a running program ends first with the I bit)
        sync = "rc::vu0_xfer(%s)" % ("true" if w & 1 else "false")
        if rs == 1 and rt != 0:
            return ("{ const VUState& s = %s; c.gpr[%d].lo = (static_cast<uint64_t>(s.vf[%d].u[1]) << 32) | s.vf[%d].u[0]; "
                    "c.gpr[%d].hi = (static_cast<uint64_t>(s.vf[%d].u[3]) << 32) | s.vf[%d].u[2]; }" % (sync, rt, rd, rd, rt, rd, rd))
        if rs == 5 and rd != 0:
            return ("{ VUState& s = %s; const u128 g = c.gpr[%d]; s.vf[%d].u[0] = static_cast<uint32_t>(g.lo); "
                    "s.vf[%d].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[%d].u[2] = static_cast<uint32_t>(g.hi); "
                    "s.vf[%d].u[3] = static_cast<uint32_t>(g.hi >> 32); }" % (sync, rt, rd, rd, rd, rd))
        return "(void)%s;" % sync
    if (w >> 25) & 0x7f != 0x25:  # COP2 with the CO bit
        return None
    u = w & 0x1ffffff
    fn = u & 63
    if (fn & 0x3c) == 0x3c and ((u & 3) | ((u >> 4) & 0x7c)) == 0x2e:  # OPMULA: cop2_fast's, or rc::cop2
        return cop2_fast(u)
    if (fn & 0x3c) == 0x3c:
        op2 = (u & 3) | ((u >> 4) & 0x7c)
        if op2 == 0x2f:  # VNOP
            return "rc::vu0_sync();"
        if op2 in (0x30, 0x31) and rt != 0:  # VMOVE / VMR32 (the interpreter's: the fields of the dest mask)
            parts = []
            for k in range(4):
                if (u >> (24 - k)) & 1:
                    parts.append("s.vf[%d].u[%d] = f[%d];" % (rt, k, k if op2 == 0x30 else (k + 1) % 4))
            return "{ VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[%d].u[0], s.vf[%d].u[1], s.vf[%d].u[2], s.vf[%d].u[3]}; %s }" % (
                rd, rd, rd, rd, " ".join(parts))
        # the EFU (VDIV, VSQRT, VRSQRT: Q at once, as rc::cop2's interpreter in macro mode; runtime/vu/vu_native.h's, the micro
        # programs' ports') and VWAITQ (only rc::cop2's wait for a running program): these went through rc::cop2, about 2 % of
        # level 7's game thread (docs/native-update.md)
        fsf, ftf = (u >> 21) & 3, (u >> 23) & 3
        if op2 == 0x38:
            return "{ VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[%d].u[%d], s.vf[%d].u[%d]); }" % (rd, fsf, rt, ftf)
        if op2 == 0x39:
            return "{ VUState& s = rc::vu0_sync(); vun::vsqrt(s, s.vf[%d].u[%d]); }" % (rt, ftf)
        if op2 == 0x3a:
            return "{ VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[%d].u[%d], s.vf[%d].u[%d]); }" % (rd, fsf, rt, ftf)
        if op2 == 0x3b:
            return "rc::vu0_sync();"
        if op2 >= 0x30:  # (lower-type special2 ops: VMTIR, VLQI, VSQI, ...; 0x20 .. 0x2e are the upper ACC forms, VADDA ... VMSUBA,
            return None  # which went through rc::cop2 too)
    elif fn >= 0x30:  # (VIADD ... : lower-type)
        return None
    fast = cop2_fast(u)
    if fast is not None:
        return fast
    code, _, nop = vu2cpp.upper(u, set(), None)
    if any("#error" in x for x in code):
        return None
    if nop:
        return "rc::vu0_sync();"
    return "{ VUState& s = rc::vu0_sync(); using namespace vun; %s }" % " ".join(code)


class _FastBlock:
    upper_res = None


def cop2_fast(u):
    """an FMAC op (ADD / SUB / MUL / MADD / MSUB and their broadcast, Q, I and ACC forms) on its four lanes at once, as the fast VU ports
    do it (engine/tools/codegen/vu2cpp_fast.py, runtime/vu/vu_native_fast.h: the lanes through SSE2, the MAC and status flags from the lane
    masks -- bit for bit the lane-by-lane code's, proved by tools/recomp/cop2_check.py); None: not such an op (the lane-by-lane code).
    The lane-by-lane form was about a tenth of the game's thread (level 4: macw, status). RAC2_RECOMP_COP2_LANES=1: that form (testing)"""
    if os.environ.get("RAC2_RECOMP_COP2_LANES"):
        return None
    dest, ft, fs, fd, fn = (u >> 21) & 15, (u >> 16) & 31, (u >> 11) & 31, (u >> 6) & 31, u & 63
    op2 = (fd << 2) | (fn & 3)
    # OPMSUB (fd.xyz = ACC - fs.yzx * ft.zxy, w's flags cleared) and OPMULA (ACC.xyz = fs.yzx * ft.zxy, w's flags kept): the cross
    # product's halves, on four lanes too (OPMULA went through rc::cop2, OPMSUB lane by lane)
    if dest == 0xe and ((fn == 0x2e and fd != 0) or ((fn & 0x3c) == 0x3c and op2 == 0x2e)):  # (OPMSUB to vf0: the old way)
        a = "cop4(_mm_shuffle_epi32(ld4(s.vf[%d]), 0xc9))" % fs  # (y z x w)
        b = "cop4(_mm_shuffle_epi32(ld4(s.vf[%d]), 0xd2))" % ft  # (z x y w)
        if fn == 0x2e:
            body = "const I4 a_ = %s; const I4 b_ = %s; const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[%d], r_);" % (a, b, fd)
        else:
            body = "const I4 a_ = %s; const I4 b_ = %s; const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_);" % (a, b)
        return "{ VUState& s = rc::vu0_sync(); using namespace vun; %s }" % body
    out, _, _ = vu2cpp_fast.Gen.upper(None, u, set(), None, {}, 0, _FastBlock())
    if not out or out[0] != "{ // four lanes":
        return None
    body = " ".join(x.strip() for x in out[1:-1]).replace("fin<", "fin_flags<").replace("(f, ", "(s, ").replace("vq(f.q)", "vq(s.q)").replace("vq(", "vun::vq(")
    return "{ VUState& s = rc::vu0_sync(); using namespace vun; %s }" % body


def _finish(n, code, funcs, tables, out_dir, core_funcs, check, refs=()):
    """An image's report and, unless checking, its files; and its functions that are SAME's"""
    same = same_matches(code, funcs, refs)
    g = ghidra_starts(n)
    own = {f.start for f in funcs}
    msg = "%-8s %6d functions, %4d jump tables" % (n, len(funcs), len(tables))
    if g is not None:
        gown = {a for a in g if code.own(a)}
        msg += "; Ghidra %d: %d not found here, %d only here" % (len(gown), len(gown - own), len(own - gown))
    msg += "\n"
    if check:
        return msg, same
    files, em = write_image(out_dir, code.im, code, funcs, tables, core_funcs, {a for _, _, a in same})
    if em.unknown_calls:
        msg += "   %d call targets outside the image's functions (dispatched at run time)\n" % len(em.unknown_calls)
    for k, v in sorted(em.bad.items()):
        msg += "   %s: %d\n" % (k, v)
    return msg, same


def _image_job(iso, n, out_dir, core_funcs, check, refs, im=None):
    """One overlay (or the front end): discovered and written (a worker process: it reads its image from the disc)."""
    code = Code(im if im is not None else images.load(iso, [n])[0])
    funcs, tables = discover(code, seeds_file(n))
    return _finish(n, code, funcs, tables, out_dir, core_funcs, check, refs)


def sources_list():
    """What the translation is made from, besides the disc: each Python module it loaded from the repository (the engine's
    codegen too) and the recompiler's data (tools/recomp's .txt, its seeds, tools/codegen/vu's images lists), as "<sha1> <path>"
    lines, the paths from the repository's root. CMakeLists.txt sums the same files again and refuses code made from others
    (an option whose hooks are missing shows in the menus and does nothing); a tool the translation does not load is left out."""
    root = os.path.dirname(os.path.dirname(HERE))
    files = set()
    for m in list(sys.modules.values()):
        f = getattr(m, "__file__", None)
        if f and os.path.abspath(f).startswith(root + os.sep) and f.endswith(".py"):
            files.add(os.path.relpath(os.path.abspath(f), root))
    for d in ("tools/recomp", "tools/recomp/seeds", "tools/codegen/vu"):
        if os.path.isdir(os.path.join(root, d)):
            files.update(d + "/" + n for n in os.listdir(os.path.join(root, d)) if n.endswith(".txt"))
    out = ""
    for n in sorted(f.replace(os.sep, "/") for f in files):
        with open(os.path.join(root, n), "rb") as f:
            out += "%s %s\n" % (hashlib.sha1(f.read()).hexdigest(), n)
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    iso = argv[0]
    check = argv[1] == "--check"
    out_dir = None if check else argv[1]
    names = argv[2:] or images.all_names()
    need = list(dict.fromkeys(["core"] + names)) if "core" in names else list(dict.fromkeys(names))
    ims = {im.name: im for im in images.load(iso, need if not ("core" in names) else images.all_names())}
    core_im = ims.get("core") or images.load(iso, ["core"])[0]
    core_code = Code(core_im)
    core_funcs = None
    results = {}
    if "core" in names:
        extra = core_seeds_from([im for n, im in ims.items() if n != "core"], core_code) | seeds_file("core")
        funcs, tables = discover(core_code, extra)
        core_funcs = {f.start for f in funcs}
        results["core"] = (core_code, funcs, tables)
    if core_funcs is None:
        # an overlay alone: the resident functions it calls exist when core is generated alongside
        funcs, _ = discover(core_code, seeds_file("core"))
        core_funcs = {f.start for f in funcs}
    msgs, sames = {}, {}
    refs = same_refs(iso, ims)
    if "core" in results:
        msgs["core"], sames["core"] = _finish("core", *results["core"], out_dir, core_funcs, check, refs)
    # the other images, each on a process of its own (they share nothing but core's functions)
    rest = [n for n in names if n != "core"]
    jobs = int(os.environ.get("RAC2_RECOMP_JOBS", "0")) or os.cpu_count() or 1
    if jobs > 1 and len(rest) > 1:
        import multiprocessing
        with multiprocessing.get_context("spawn").Pool(min(jobs, len(rest))) as pool:
            for n, m in zip(rest, pool.starmap(_image_job, [(iso, n, out_dir, core_funcs, check, refs) for n in rest])):
                msgs[n], sames[n] = m
    else:
        for n in rest:
            msgs[n], sames[n] = _image_job(iso, n, out_dir, core_funcs, check, refs, ims.get(n))
    for n in names:
        print(msgs[n], end="")
    for rn, ra, _ in refs:
        print("same as %s 0x%08x: %d images" % (rn, ra, sum(1 for n in names for r in sames[n] if r[:2] == (rn, ra))))
    results = {n: None for n in names}
    if not check:
        with _Out(os.path.join(out_dir, "images.cpp")) as f:
            f.write("// generated by tools/recomp/recomp.py: the generated images\n")
            f.write("#include <runtime/recomp/rc_runtime.h>\n")
            for n in results:
                f.write("namespace rac2::rc::img_%s { const ImageDesc* image(); }\n" % n)
            f.write("namespace rac2::vu0 { void register_generated_programs(); }\n")
            f.write("namespace rac2::vu1 { void register_generated_programs(); }\n")
            f.write("namespace rac2::rc {\nvoid register_generated_images() {\n")
            for n in results:
                f.write("    register_image(img_%s::image());\n" % n)
            for n in results:  # (overrides.txt `same`: the copies of a ported function)
                for rn, ra, a in sames[n]:
                    f.write('    register_same("%s", 0x%08xu, "%s", 0x%08xu);\n' % (rn, ra, n, a))
            f.write("    rac2::vu0::register_generated_programs();\n")
            f.write("    rac2::vu1::register_generated_programs();\n")
            f.write("}\n}\n")
        # the VU micro programs (tools/codegen/gen_vu.py), from the micro images tools/codegen/vu/vu<n>.txt rebuilds from the
        # disc's .vutext (tools/codegen/vu_manifest.py); RAC2_VU_IMAGES=<dir> takes a capture run's images instead
        # (<dir>/vu0, <dir>/vu1)
        root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
        sys.path.insert(0, os.path.join(root, "tools", "codegen"))
        import gen_vu
        import vu_manifest
        for unit in (0, 1):
            img_dir = os.path.join(os.environ["RAC2_VU_IMAGES"], "vu%d" % unit) if os.environ.get("RAC2_VU_IMAGES") else None
            if img_dir is None:
                img_dir = os.path.join(out_dir, "vu_images", "vu%d" % unit)
                vu_manifest.build(iso, unit, os.path.join(root, "tools", "codegen", "vu", "vu%d.txt" % unit), img_dir)
            gen_vu.main(unit, img_dir, os.path.join(out_dir, "vu%d" % unit))
        with open(os.path.join(out_dir, "sources.txt"), "w", newline="") as f:
            f.write(sources_list())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
