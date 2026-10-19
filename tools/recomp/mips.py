"""R5900 decoding for the recompiler: each word -> (name, fields), and its control flow.

Names are the canonical forms of the EE Core Instruction Set Manual (COP2 macro operations are one
`COP2` form decoded at run time by the VU interpreter). Unknown encodings decode to `INVALID`.
"""

SPECIAL = {0x00: "SLL", 0x02: "SRL", 0x03: "SRA", 0x04: "SLLV", 0x06: "SRLV", 0x07: "SRAV", 0x08: "JR", 0x09: "JALR",
           0x0A: "MOVZ", 0x0B: "MOVN", 0x0C: "SYSCALL", 0x0D: "BREAK", 0x0F: "SYNC", 0x10: "MFHI", 0x11: "MTHI",
           0x12: "MFLO", 0x13: "MTLO", 0x14: "DSLLV", 0x16: "DSRLV", 0x17: "DSRAV", 0x18: "MULT", 0x19: "MULTU",
           0x1A: "DIV", 0x1B: "DIVU", 0x20: "ADD", 0x21: "ADDU", 0x22: "SUB", 0x23: "SUBU", 0x24: "AND", 0x25: "OR",
           0x26: "XOR", 0x27: "NOR", 0x28: "MFSA", 0x29: "MTSA", 0x2A: "SLT", 0x2B: "SLTU", 0x2C: "DADD",
           0x2D: "DADDU", 0x2E: "DSUB", 0x2F: "DSUBU", 0x30: "TGE", 0x31: "TGEU", 0x32: "TLT", 0x33: "TLTU",
           0x34: "TEQ", 0x36: "TNE", 0x38: "DSLL", 0x3A: "DSRL", 0x3B: "DSRA", 0x3C: "DSLL32", 0x3E: "DSRL32",
           0x3F: "DSRA32"}
REGIMM = {0x00: "BLTZ", 0x01: "BGEZ", 0x02: "BLTZL", 0x03: "BGEZL", 0x08: "TGEI", 0x09: "TGEIU", 0x0A: "TLTI",
          0x0B: "TLTIU", 0x0C: "TEQI", 0x0E: "TNEI", 0x10: "BLTZAL", 0x11: "BGEZAL", 0x12: "BLTZALL",
          0x13: "BGEZALL", 0x18: "MTSAB", 0x19: "MTSAH"}
OPCODE = {0x02: "J", 0x03: "JAL", 0x04: "BEQ", 0x05: "BNE", 0x06: "BLEZ", 0x07: "BGTZ", 0x08: "ADDI", 0x09: "ADDIU",
          0x0A: "SLTI", 0x0B: "SLTIU", 0x0C: "ANDI", 0x0D: "ORI", 0x0E: "XORI", 0x0F: "LUI", 0x14: "BEQL",
          0x15: "BNEL", 0x16: "BLEZL", 0x17: "BGTZL", 0x18: "DADDI", 0x19: "DADDIU", 0x1A: "LDL", 0x1B: "LDR",
          0x1E: "LQ", 0x1F: "SQ", 0x20: "LB", 0x21: "LH", 0x22: "LWL", 0x23: "LW", 0x24: "LBU", 0x25: "LHU",
          0x26: "LWR", 0x27: "LWU", 0x28: "SB", 0x29: "SH", 0x2A: "SWL", 0x2B: "SW", 0x2C: "SDL", 0x2D: "SDR",
          0x2E: "SWR", 0x2F: "CACHE", 0x31: "LWC1", 0x33: "PREF", 0x36: "LQC2", 0x37: "LD", 0x39: "SWC1",
          0x3E: "SQC2", 0x3F: "SD"}
MMI = {0x00: "MADD", 0x01: "MADDU", 0x04: "PLZCW", 0x10: "MFHI1", 0x11: "MTHI1", 0x12: "MFLO1", 0x13: "MTLO1",
       0x18: "MULT1", 0x19: "MULTU1", 0x1A: "DIV1", 0x1B: "DIVU1", 0x20: "MADD1", 0x21: "MADDU1", 0x30: "PMFHL",
       0x31: "PMTHL", 0x34: "PSLLH", 0x36: "PSRLH", 0x37: "PSRAH", 0x3C: "PSLLW", 0x3E: "PSRLW", 0x3F: "PSRAW"}
MMI0 = {0x00: "PADDW", 0x01: "PSUBW", 0x02: "PCGTW", 0x03: "PMAXW", 0x04: "PADDH", 0x05: "PSUBH", 0x06: "PCGTH",
        0x07: "PMAXH", 0x08: "PADDB", 0x09: "PSUBB", 0x0A: "PCGTB", 0x10: "PADDSW", 0x11: "PSUBSW", 0x12: "PEXTLW",
        0x13: "PPACW", 0x14: "PADDSH", 0x15: "PSUBSH", 0x16: "PEXTLH", 0x17: "PPACH", 0x18: "PADDSB",
        0x19: "PSUBSB", 0x1A: "PEXTLB", 0x1B: "PPACB", 0x1E: "PEXT5", 0x1F: "PPAC5"}
MMI1 = {0x01: "PABSW", 0x02: "PCEQW", 0x03: "PMINW", 0x04: "PADSBH", 0x05: "PABSH", 0x06: "PCEQH", 0x07: "PMINH",
        0x0A: "PCEQB", 0x10: "PADDUW", 0x11: "PSUBUW", 0x12: "PEXTUW", 0x14: "PADDUH", 0x15: "PSUBUH",
        0x16: "PEXTUH", 0x18: "PADDUB", 0x19: "PSUBUB", 0x1A: "PEXTUB", 0x1B: "QFSRV"}
MMI2 = {0x00: "PMADDW", 0x02: "PSLLVW", 0x03: "PSRLVW", 0x04: "PMSUBW", 0x08: "PMFHI", 0x09: "PMFLO", 0x0A: "PINTH",
        0x0C: "PMULTW", 0x0D: "PDIVW", 0x0E: "PCPYLD", 0x10: "PMADDH", 0x11: "PHMADH", 0x12: "PAND", 0x13: "PXOR",
        0x14: "PMSUBH", 0x15: "PHMSBH", 0x1A: "PEXEH", 0x1B: "PREVH", 0x1C: "PMULTH", 0x1D: "PDIVBW",
        0x1E: "PEXEW", 0x1F: "PROT3W"}
MMI3 = {0x00: "PMADDUW", 0x03: "PSRAVW", 0x08: "PMTHI", 0x09: "PMTLO", 0x0A: "PINTEH", 0x0C: "PMULTUW",
        0x0D: "PDIVUW", 0x0E: "PCPYUD", 0x12: "POR", 0x13: "PNOR", 0x1A: "PEXCH", 0x1B: "PCPYH", 0x1E: "PEXCW"}
COP1_S = {0x00: "ADD_S", 0x01: "SUB_S", 0x02: "MUL_S", 0x03: "DIV_S", 0x04: "SQRT_S", 0x05: "ABS_S", 0x06: "MOV_S",
          0x07: "NEG_S", 0x16: "RSQRT_S", 0x18: "ADDA_S", 0x19: "SUBA_S", 0x1A: "MULA_S", 0x1C: "MADD_S",
          0x1D: "MSUB_S", 0x1E: "MADDA_S", 0x1F: "MSUBA_S", 0x24: "CVT_W_S", 0x28: "MAX_S", 0x29: "MIN_S",
          0x30: "C_F_S", 0x32: "C_EQ_S", 0x34: "C_LT_S", 0x36: "C_LE_S"}
COP0_C0 = {0x01: "TLBR", 0x02: "TLBWI", 0x06: "TLBWR", 0x08: "TLBP", 0x18: "ERET", 0x38: "EI", 0x39: "DI"}
BC = ("F", "T", "FL", "TL")

BRANCHES = {"BEQ", "BNE", "BLEZ", "BGTZ", "BEQL", "BNEL", "BLEZL", "BGTZL", "BLTZ", "BGEZ", "BLTZL", "BGEZL",
            "BLTZAL", "BGEZAL", "BLTZALL", "BGEZALL", "BC0F", "BC0T", "BC0FL", "BC0TL", "BC1F", "BC1T", "BC1FL",
            "BC1TL", "BC2F", "BC2T", "BC2FL", "BC2TL"}


def sx16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


class Insn:
    __slots__ = ("pc", "w", "name", "op", "rs", "rt", "rd", "sa", "fn", "imm", "simm")

    def __init__(self, pc, w):
        self.pc, self.w = pc, w
        self.op, self.rs, self.rt, self.rd = w >> 26, (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
        self.sa, self.fn, self.imm = (w >> 6) & 31, w & 63, w & 0xFFFF
        self.simm = sx16(self.imm)
        self.name = _name(self)

    # control flow
    @property
    def is_branch(self):
        return self.name in BRANCHES

    @property
    def likely(self):
        return self.name.endswith("L") and self.is_branch and self.name not in ("BLTZAL", "BGEZAL") \
            or self.name in ("BLTZALL", "BGEZALL")

    @property
    def links(self):
        return self.name in ("JAL", "JALR", "BLTZAL", "BGEZAL", "BLTZALL", "BGEZALL")

    @property
    def has_delay(self):
        return self.is_branch or self.name in ("J", "JAL", "JR", "JALR")

    @property
    def branch_target(self):
        return (self.pc + 4 + (self.simm << 2)) & 0xFFFFFFFF

    @property
    def jump_target(self):
        return ((self.pc + 4) & 0xF0000000) | ((self.w & 0x03FFFFFF) << 2)

    @property
    def always(self):  # an unconditional branch (b / bal)
        if self.name in ("BEQ", "BEQL") and self.rs == self.rt:
            return True
        return self.name in ("BGEZ", "BGEZAL", "BGEZL", "BGEZALL") and self.rs == 0

    @property
    def ends_flow(self):  # no fall-through past the delay slot
        return self.name in ("J", "JR") or (self.is_branch and self.always and not self.links)


def _name(i):
    op = i.op
    if op == 0:
        if i.w == 0:
            return "NOP"
        return SPECIAL.get(i.fn, "INVALID")
    if op == 1:
        return REGIMM.get(i.rt, "INVALID")
    if op == 0x10:
        if i.rs == 0x00:
            return "MFC0"
        if i.rs == 0x04:
            return "MTC0"
        if i.rs == 0x08:
            return "BC0" + BC[i.rt] if i.rt < 4 else "INVALID"
        if i.rs == 0x10:
            return COP0_C0.get(i.fn, "INVALID")
        return "INVALID"
    if op == 0x11:
        if i.rs == 0x00:
            return "MFC1"
        if i.rs == 0x02:
            return "CFC1"
        if i.rs == 0x04:
            return "MTC1"
        if i.rs == 0x06:
            return "CTC1"
        if i.rs == 0x08:
            return "BC1" + BC[i.rt] if i.rt < 4 else "INVALID"
        if i.rs == 0x10:
            return COP1_S.get(i.fn, "INVALID")
        if i.rs == 0x14:
            return "CVT_S_W" if i.fn == 0x20 else "INVALID"
        return "INVALID"
    if op == 0x12:
        if i.rs == 0x08:
            return "BC2" + BC[i.rt] if i.rt < 4 else "INVALID"
        if i.rs in (0x01, 0x02, 0x05, 0x06) or i.rs >= 0x10:
            if i.rs >= 0x10 and i.fn in (0x38, 0x39):
                return "VCALLMS" if i.fn == 0x38 else "VCALLMSR"
            return "COP2"
        return "INVALID"
    if op == 0x1C:
        if i.fn == 0x08:
            return MMI0.get(i.sa, "INVALID")
        if i.fn == 0x28:
            return MMI1.get(i.sa, "INVALID")
        if i.fn == 0x09:
            return MMI2.get(i.sa, "INVALID")
        if i.fn == 0x29:
            return MMI3.get(i.sa, "INVALID")
        if i.fn == 0x30:
            return {0: "PMFHL_LW", 1: "PMFHL_UW", 2: "PMFHL_SLW", 3: "PMFHL_LH", 4: "PMFHL_SH"}.get(i.sa, "INVALID")
        if i.fn == 0x31:
            return "PMTHL_LW" if i.sa == 0 else "INVALID"
        return MMI.get(i.fn, "INVALID")
    return OPCODE.get(op, "INVALID")


LOADS = {"LB", "LBU", "LH", "LHU", "LW", "LWU", "LD", "LQ", "LWL", "LWR", "LDL", "LDR"}
