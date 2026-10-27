#!/usr/bin/env python3
"""The body of a hand port kept instruction for instruction (docs/image-table.md: the moby draw loop, the world passes'
leaves), written from level01's copy as the recompiler emits it, with its addresses from the images' table.

usage: port_body.py <iso> <name>      (a function of tools/recomp/image_table.py's FUNCTIONS; EXTENT gives its length)

The function, from its start to its end (its first `jr ra`, or EXTENT), is emitted as one C++ body by the recompiler's
own Emitter (tools/recomp/recomp.py: the same statements, VU0 macro code included, so the port's results are the
generated code's bit for bit), its branches gotos to labels by level01's address. Then what differs between the images
is taken from the table instead of level01's words:

- a `lui` + offset that builds one of GLOBALS' addresses: `hi(G.<name>)` and the offset `lo(G.<name>)` (or the other
  global's distance from that high half); a gp offset: `G.<name> - t.gp`. An address that is not named stops the tool
  (name it in GLOBALS: the table finds it in every image);
- a call: `rc::call(c, t.f.<name>)` (FUNCTIONS' names), its return address `F + <offset>` (F: this image's copy);
- a code address inside the function (a return address it stores, `jr` to it): `F + <offset>`, and the `jr` a switch on
  the offset.

Constants built by a `lui` (floats, the scratchpad 0x70000000, the hardware's 0x1000xxxx) stay as they are; the table's
check (image_table.py) proves them the same in every image. The output is pasted into the port and reviewed by hand.
"""
import contextlib
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import image_table as it  # noqa: E402
import images  # noqa: E402
import recomp  # noqa: E402


def name_of(v):
    """GLOBALS' name for a level01 address (or a BLOCKS' + its offset), or None (every address the port uses is named: the
    table finds it in each image)."""
    if v in it.GLOBALS:
        return "G.%s" % it.GLOBALS[v]
    for base, size in it.BLOCKS.items():  # (inside a block: its offset the same in every image, the table checks it)
        if base < v < base + size:
            return "(G.%s + 0x%x)" % (it.GLOBALS[base], v - base)
    return None


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    iso, name = argv[0], argv[1]
    start = next(a for a, n in it.FUNCTIONS.items() if n == name)
    with contextlib.redirect_stdout(sys.stderr):  # (fixes.py's notes)
        im = images.load(iso, ["core", it.REF])[1]
    ins = it.function(im, start, it.EXTENT.get(name))
    end = ins[-1].pc + 4
    code = recomp.Code(im)
    for i in ins:
        if code.ins[i.pc].w != i.w:
            raise SystemExit("port_body: %08x patched by fixes.py (%08x, the disc's %08x)" % (i.pc, code.ins[i.pc].w, i.w))
    hooks = {a: h for a, h in getattr(im, "hooks", {}).items() if start <= a < end}
    lui_of = {}
    refs, used = it.refs(ins, lui_of)
    idx = {i.pc: k for k, i in enumerate(ins)}

    unnamed = set()
    expr = {}  # index -> the address it makes, as C++ (abs / gp places)
    for k, kind, v in refs:
        if kind == "abs":
            if start <= v < end:
                expr[k] = "(F + 0x%x)" % (v - start)
            elif v >= 0x02000000 or v >> 28 == 1 or v < 0x100000 and v not in it.GLOBALS or v in it.CONSTANTS:
                continue  # (a constant, the scratchpad, the hardware)
            else:
                e = name_of(v)
                if e is None:
                    unnamed.add(v)
                expr[k] = e
        elif kind == "gp":
            v = (0x1AEFF0 + v) & 0xFFFFFFFF
            e = name_of(v)
            if e is None:
                unnamed.add(v)
            expr[k] = e
    calls = {ins[k].pc: v for k, kind, v in refs if kind == "call"}
    for t in calls.values():
        if t not in it.FUNCTIONS and not start <= t < end:
            unnamed.add(t)
    # its own subroutines (a `jal` inside the function: the stages of the tie pass): a goto, the return address F + its
    # offset, and each `jr ra` a switch on the return addresses (the function's own return otherwise)
    subs = sorted({t for t in calls.values() if start <= t < end})
    rets = sorted({pc + 8 for pc, t in calls.items() if start <= t < end})
    if unnamed:
        raise SystemExit("port_body: %s: name these in image_table.py: %s" % (name, " ".join("%08x" % a for a in sorted(unnamed))))

    # each lui: the first address it makes is its base; the others' offsets from the base's high half
    lui_base = {}
    for k in sorted(lui_of):
        if k in expr:
            for j in lui_of[k]:
                lui_base.setdefault(j, expr[k])
    repl = {}  # pc -> the statement
    for j, base in lui_base.items():
        i = ins[j]
        repl[i.pc] = "c.set32(%d, static_cast<int32_t>(hi(%s)));" % (i.rt, base)
    imm = {}  # pc -> the immediate's C++
    for k, e in expr.items():
        i = ins[k]
        if refs and k in lui_of:
            base = lui_base[min(lui_of[k])]
            imm[i.pc] = "lo(%s)" % e if base == e else "static_cast<int32_t>(%s - hi(%s))" % (e, base)
        elif any(kk == k and kind == "gp" for kk, kind, _ in refs):
            imm[i.pc] = "static_cast<int32_t>(%s - t.gp)" % e
        else:
            imm[i.pc] = "lo(%s)" % e
    simple0 = recomp.simple

    def simple(i):
        if i.pc in repl:
            return repl[i.pc]
        s = simple0(i)
        if i.pc in imm:
            s2 = re.sub(r", (-?\d+|0x[0-9a-f]+u)\);$", ", %s);" % imm[i.pc], s)
            if s2 == s:
                raise SystemExit("port_body: %08x: no immediate in %s" % (i.pc, s))
            s = s2
        return s

    recomp.simple = simple
    f = recomp.Function(start, end)
    em = recomp.Emitter(code, [f], {}, "img_" + it.REF, "rac2::rc::img_core", None)
    em.call_stmt = lambda t: ("goto L_%08x;" % t) if start <= t < end else "rc::call(c, t.f.%s);" % it.FUNCTIONS[t]
    lines = em.function(f)
    recomp.simple = simple0
    targets = sorted({v for k, kind, v in refs if kind == "abs" and start <= v < end})
    need = set(subs) | set(rets) | set(targets)  # (labels: its subroutines, their returns, its stored code addresses)
    if need:
        have = {ln[2:10] for ln in lines if re.match(r"L_[0-9a-f]{8}:;", ln)}
        lines2 = []
        for ln in lines:
            m = re.match(r"    \S.*  // ([0-9a-f]{8}) ", ln)
            if m and int(m.group(1), 16) in need and m.group(1) not in have:
                lines2.append("L_%s:;" % m.group(1))
                have.add(m.group(1))
            lines2.append(ln)
        missing = [a for a in sorted(need) if "%08x" % a not in have]
        if missing:
            raise SystemExit("port_body: no place for the labels %s" % " ".join("%08x" % a for a in missing))
        lines = []
        k = 0
        while k < len(lines2):
            ln = lines2[k]
            if rets and " jr ra /" in ln and k + 1 < len(lines2) and lines2[k + 1].strip() == "return;":
                ds, cm = ln.split("  // ", 1)
                lines.append("    { const uint32_t to = W(c, 31);  // " + cm)
                lines.append("  " + ds)
                lines.append("      switch (to - F) {")
                lines += ["      case 0x%xu: goto L_%08x;" % (r - start, r) for r in rets]
                lines.append("      default: return; } }")
                k += 2
                continue
            lines.append(ln)
            k += 1
    out = []
    for ln in lines[1:-1]:
        ln = re.sub(r"setw\(c, 31, 0x([0-9a-f]{8})u\);", lambda m: "setw(c, 31, F + 0x%xu);" % (int(m.group(1), 16) - start), ln)
        if "bool br = false" in ln:
            continue
        if "fell off the end of the code" in ln:
            out.append("    // (not reached: the last block jumps back or returns)")
            continue
        if "const uint32_t t = W(c," in ln:
            ln = ln.replace("const uint32_t t = W(c,", "const uint32_t to = W(c,")
        if ln.strip() == "if (t == ra0) return;":
            out.append("  switch (to - F) {")
            for v in targets:
                out.append("  case 0x%xu: goto L_%08x;" % (v - start, v))
            out.append("  default: break; }")
            out.append("  if (to == ra0) return;")
            continue
        if ln.strip() == "RC_TAIL return rc::lookup(t)(c); }":
            out.append('  rc::bad(c, 0x%08xu, to, "jr: not a return of this function"); return; }' % end)
            continue
        if "RC_TAIL" in ln or "rc::lookup" in ln:
            raise SystemExit("port_body: a jump out of the function: %s" % ln)
        out.append(ln)
    for a, h in sorted(hooks.items()):
        print("// port_body: fixes.py hook at %08x: %s" % (a, h), file=sys.stderr)
    print("// %s: level01 %08x .. %08x (%d instructions)" % (name, start, end, len(ins)))
    print("\n".join(out))


if __name__ == "__main__":
    main(sys.argv[1:])
