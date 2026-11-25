#!/usr/bin/env python3
"""A hand port's VU0 registers as the function's own (src/game/vu_promote.h): for each named function, a copy `<name>_vp` written
at the file's end (a block of its own, made again on each run) whose VU0 statements work on a local array (VP: vf0 .. vf31, ACC),
and a line at the original's top that calls it under RAC2_WORLD_CULL_FAST with no micro program running (vp_can).

  - rc::vu0_sync() / rc::vu0_xfer(true)  -> VS  (the copy is taken with no micro program running and none starts in it: a VCALLMS
                                            is refused)
  - rc::vu0_xfer(false)                   -> VS
  - s.vf[N] / s.acc                       -> VP[N] / VP[kVpAcc]
  - I_LQC2 / I_SQC2                       -> vp_lqc2 / vp_sqc2
  - rc::cop2 or a host hook on VU0 (world_lod_tie_class; rc::bad): the registers written to VU0 before it, loaded after it;
    VDIV / VSQRT / VRSQRT: only the registers they read written before (they write Q and the status flag); VWAITQ / CFC2 / CTC2:
    nothing (no vf register); a return: written before it; the function's end: written.
Any other mention of VU0's state in a function is an error (the transform would not know it).

usage: promote_vu.py <file.cpp> <function>...
"""
import re
import sys

BEGIN = "// ---- tools/recomp/promote_vu.py: the functions below are made from the ones above it; do not edit ----"
END = "// ---- tools/recomp/promote_vu.py: end ----"
BOUNDARY = re.compile(r"rc::cop2\(|\bworld_lod_tie_class\(|rc::bad\(")


def promote(body):
    out = []
    for ln in body:
        code, sep, comment = ln.partition("  //")
        c = code
        if "vcallms" in comment or "vcallms" in c:
            raise SystemExit("a VCALLMS: a micro program would run inside the copy (vu_promote.h's vp_can): " + ln.strip())
        c = c.replace("rc::vu0_sync()", "VS").replace("rc::vu0_xfer(true)", "VS")
        c = c.replace("rc::vu0_xfer(false)", "VS")
        c = re.sub(r"\bs\.vf\[(\d+)\]", r"VP[\1]", c)
        c = re.sub(r"\bs\.acc\b", "VP[kVpAcc]", c)
        c = c.replace("I_LQC2(c, ", "vp_lqc2(c, VP, ").replace("I_SQC2(c, ", "vp_sqc2(c, VP, ")
        if re.search(r"\bs\.vf\b|\bs\.acc\b|vu0::|vu0_state|rc::lqc2|rc::sqc2|vcallms", c):
            raise SystemExit("unknown VU0 use: " + ln.strip())
        # (the writes wrapped around the statement itself, not put at the line's start: a label -- `default:`, `L_...:;` -- may stand
        # between)
        op = re.match(r" [0-9a-f]{8} (\w+)\s*(.*)", comment)

        def wrap(m):
            st = m.group(0)
            if st.startswith("rc::cop2(") and op and op.group(1) in ("vdiv", "vsqrt", "vrsqrt"):
                # (they read the named registers, write Q and the status flag: those registers written to VU0, nothing loaded)
                regs = sorted(set(re.findall(r"vf(\d+)", op.group(2))), key=int)
                return "{ " + "".join("vp_put(VS, VP, %s); " % r for r in regs) + st + " }"
            if st.startswith("rc::cop2(") and op and op.group(1) in ("vwaitq", "cfc2", "ctc2"):
                return st  # (no vf register: Q, the integer and control registers stay VU0's)
            return "{ vp_store(VS, VP); " + st + " vp_load(VS, VP); }"
        c = re.sub(r"(?:rc::cop2|\bworld_lod_tie_class|rc::bad)\([^;]*\);", wrap, c)
        c = re.sub(r"\breturn;", "{ vp_store(VS, VP); return; }", c)
        if re.search(r"\breturn\b(?!;)", re.sub(r"\"[^\"]*\"", "", c)):
            raise SystemExit("a return with a value: " + ln.strip())
        out.append(c + sep + comment)
    return out


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    path, names = argv[0], argv[1:]
    text = open(path).read()
    if BEGIN in text:
        text = text[:text.index(BEGIN)].rstrip("\n") + "\n" + text[text.index(END) + len(END):].lstrip("\n")
    lines = text.split("\n")
    made = []
    for name in names:
        head = "void %s(Ctx& c) {" % name
        i = lines.index(head)
        j = i
        while lines[j] != "}":
            j += 1
        body = [l for l in lines[i + 1:j] if "promote_vu.py" not in l]
        hook = "    if (vp_can()) { %s_vp(c); return; }  // (tools/recomp/promote_vu.py: its VU0 registers its own)" % name
        decl = "void %s_vp(Ctx& c);" % name
        if "promote_vu.py: its VU0 registers its own" in lines[i + 1]:
            lines[i + 1] = hook
        else:
            lines.insert(i + 1, hook)
        if decl not in lines:
            # (the declaration above the original's comment block)
            k = i
            while k > 0 and lines[k - 1].startswith("//"):
                k -= 1
            lines.insert(k, decl)
        vp = ["void %s_vp(Ctx& c) {" % name,
              "    VUState& VS = rc::vu0_xfer(false);",
              "    VUVector VP[33];",
              "    vp_load(VS, VP);"]
        vp += promote(body)
        vp += ["    vp_store(VS, VP);", "}", ""]
        made += vp
    # the block before the file's closing namespace
    k = len(lines) - 1
    while not lines[k].startswith("}  // namespace"):
        k -= 1
    lines[k:k] = [BEGIN, ""] + made + [END, ""]
    open(path, "w").write("\n".join(lines))
    print(path, ": ", ", ".join(names), " promoted", sep="")


if __name__ == "__main__":
    main(sys.argv[1:])
