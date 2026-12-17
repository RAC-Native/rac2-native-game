#!/usr/bin/env python3
# usage: gen_vu.py <unit 0|1> <image dir> <out dir>    (recomp.py runs it, on the images tools/codegen/vu_manifest.py rebuilds)
#
# The game's VU micro programs as C++ (runtime/vu/vu0.h / vu1.h's ported programs), from the micro memory
# images the game started programs on, captured by a run (RAC2_VU0_DUMP_IMAGES / RAC2_VU1_DUMP_IMAGES=<image dir>
# with the programs on the interpreter: img_<hash>.bin, the whole micro memory; starts.txt, "<image hash> <start>"
# per entry seen; cover_<hash>.txt, the code the runs went through: "x <pc>" run, "j <pc>" a taken jump's landing):
#   - the code reachable from an image's entries (branches followed, a JAL's return, up to the E bit) or seen run, cut
#     where it has a gap of more than 8 instructions, is a program each; programs of two images that hold the same code over
#     their joined ranges are one port;
#   - each port is the exact step function (the engine's vu2cpp.py) and the fast form (vu2cpp_fast.py, basic blocks; for VU0 it
#     stops at a taken backward jump, where the EE may be waited on) over the range, registered under the range's hash:
#     a start on the same code runs the port; a pc outside the range (a computed jump the capture did not see) runs on
#     the interpreter (VuMicroRun::step), other code wholly on the interpreter.
# Writes <out dir>/p<hash>.cpp per port and <out dir>/programs.cpp, the registration (no images: empty).
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(1, os.path.join(HERE, "../../engine/tools/codegen"))  # (the generators are the engine's)
import vu2cpp as X  # noqa: E402
import vu2cpp_fast as F  # noqa: E402

X.CYCLES = True  # (RAC2's VUs count cycles: engine/docs/shared-code.md)

BRANCH = {0x20: 'b', 0x21: 'bal', 0x24: 'jr', 0x25: 'jalr', 0x28: 'bc', 0x29: 'bc', 0x2c: 'bc', 0x2d: 'bc', 0x2e: 'bc', 0x2f: 'bc'}


def code_hash(words):  # runtime/vu's code_hash (fnv1a64 over the little-endian bytes)
    h = 0xcbf29ce484222325
    for b in words:
        h ^= b
        h = (h * 0x100000001b3) & 0xffffffffffffffff
    return h


def reach(mem, entries, size, mask):
    seen = set()
    todo = list(entries)
    while todo:
        pc = todo.pop()
        while pc not in seen and pc < size:
            seen.add(pc)
            lo, up = struct.unpack_from('<II', mem, pc * 8)
            if up & 0x40000000:
                seen.add(pc + 1)
                break
            if not up & 0x80000000 and not lo & 0x80000000:
                op = (lo >> 25) & 0x7f
                if op in BRANCH:
                    imm = lo & 0x7ff
                    if imm & 0x400:
                        imm -= 0x800
                    seen.add(pc + 1)
                    kind = BRANCH[op]
                    if kind not in ('jr', 'jalr'):
                        todo.append((pc + 1 + imm) & mask)
                    if kind in ('bal', 'jalr', 'bc'):
                        todo.append(pc + 2)
                    break
            pc += 1
    return {pc for pc in seen if pc < size}


def read_cover(img_dir, h):
    """cover_<h>.txt: (the pcs run, the taken jumps' landings)"""
    ran, jumps = set(), set()
    cf = os.path.join(img_dir, f'cover_{h}.txt')
    if os.path.exists(cf):
        for line in open(cf):
            k, v = line.split()
            (ran if k == 'x' else jumps).add(int(v, 16))
    return ran, jumps


GAP = 8


def image_segments(mem, starts, cover, size, mask):
    """An image's stretches of code, [(first, last, entries)]: what is reached from its entries or seen run, cut where it
    has a gap of more than GAP instructions."""
    ran, jumps = cover
    ss = set(starts) | jumps
    code = sorted(reach(mem, ss, size, mask) | {p for p in ran if p < size})
    out = []
    first = prev = code[0]
    for pc in code[1:] + [None]:
        if pc is None or pc - prev > GAP:
            out.append((first, prev, {e for e in ss if first <= e <= prev}))
            first = pc
        if pc is not None:
            prev = pc
    return out


def main(unit, img_dir, out_dir):
    size = 2048 if unit == 1 else 512
    # VU1: branch / JR targets wrap in its 2048-instruction micro memory; VU0's run has no wrap (a target past it stops the program)
    X.TGT_MASK = 0x7ff if unit == 1 else 0xffff
    mask = X.TGT_MASK
    starts = {}
    path = os.path.join(img_dir, 'starts.txt')
    if os.path.exists(path):
        for line in open(path):
            h, s = line.split()
            starts.setdefault(h, set()).add(int(s, 16))
    segs = []  # [mem, first, last, entries]
    for h, ss in sorted(starts.items()):
        f = os.path.join(img_dir, f'img_{h}.bin')
        if not os.path.exists(f):
            continue
        mem = open(f, 'rb').read()
        for first, last, entries in image_segments(mem, ss, read_cover(img_dir, h), size, mask):
            segs.append([mem, first, last, entries])
    # segments that hold the same code over the union of their two ranges are one program (with both entry sets)
    merged = True
    while merged:
        merged = False
        for a in range(len(segs)):
            for b in range(a + 1, len(segs)):
                A, B = segs[a], segs[b]
                if A[2] < B[1] or B[2] < A[1]:
                    continue
                lo, hi = min(A[1], B[1]), max(A[2], B[2])
                if A[0][lo * 8:(hi + 1) * 8] == B[0][lo * 8:(hi + 1) * 8]:
                    A[1], A[2] = lo, hi
                    A[3] |= B[3]
                    del segs[b]
                    merged = True
                    break
            if merged:
                break
    ports = {}  # range hash -> (mem, first, last, entries)
    for mem, first, last, ss in segs:
        if ss:
            ports[code_hash(mem[first * 8:(last + 1) * 8])] = (mem, first, last, ss)

    os.makedirs(out_dir, exist_ok=True)
    written = set()

    def write(name, text):  # only when changed (an incremental build)
        written.add(name)
        path = os.path.join(out_dir, name)
        if not os.path.exists(path) or open(path).read() != text:
            with open(path, 'w') as f:
                f.write(text)
    ns = f'rac2::vu{unit}'
    head = [f'// generated by tools/codegen/gen_vu.py from the VU{unit} micro images a run captured (RAC2_VU{unit}_DUMP_IMAGES)',
            '#include <runtime/vu/vu0.h>', '#include <runtime/vu/vu1.h>', '#include <runtime/vu/vu_native.h>', '#include <runtime/vu/vu_native_fast.h>', '']
    decl, reg = [], []
    for rh, (mem, first, last, entries) in sorted(ports.items()):
        n = f'p{rh:016x}'
        o = head + [f'namespace {ns}::gen {{', 'using namespace rac2;', X.gen(mem, first, last, f'{n}_x'),
                    F.gen_fast(mem, first, last, n, sorted(entries), f'{n}_x', unit == 0, size)]
        decl += [f'bool {n}(VUState& s, VuPipe& p);', f'bool {n}_x(VUState& s, VuPipe& p);']
        if unit == 1:
            o += [f'void {n}_run(VUState& s, uint32_t start, const std::function<void(uint32_t)>& kick) {{',
                  '    s.xgkick_hook = kick;', '    VuMicroRun run;', f'    run.start(s, vu1_global().micro.data(), 2048, start, {n});', '    run.set_pc_mask(0x7ff);', '    run.set_resolver(port_step_at);',
                  '    for (uint64_t k = 0; ++k <= 2000000 && run.step();) {', '    }', '    run.finish();', '    s.xgkick_hook = nullptr;', '}']
            decl.append(f'void {n}_run(VUState& s, uint32_t start, const std::function<void(uint32_t)>& kick);')
            reg.append(f'    register_program({first}, {last + 1 - first}, 0x{rh:016x}ull, gen::{n}_run, "vu1 {rh:016x} {first:#x}..{last:#x}");')
            reg.append(f'    register_program_steps(0x{rh:016x}ull, gen::{n}, gen::{n}_x);')
        else:
            reg.append(f'    register_program({first}, {last + 1 - first}, 0x{rh:016x}ull, gen::{n}, "vu0 {rh:016x} {first:#x}..{last:#x}");')
        o += [f'}}  // namespace {ns}::gen', '']
        write(f'{n}.cpp', '\n'.join(o))
        sys.stderr.write(f'[gen_vu] vu{unit} {rh:016x}: {first:#x}..{last:#x}, {len(entries)} entries\n')
    o = head[:5] + ['', f'namespace {ns}::gen {{', 'using namespace rac2;'] + decl + ['}', f'namespace {ns} {{', 'void register_generated_programs() {'] + reg + \
        ['}', f'}}  // namespace {ns}', '']
    write('programs.cpp', '\n'.join(o))
    for f in os.listdir(out_dir):
        if f.endswith('.cpp') and f not in written:
            os.remove(os.path.join(out_dir, f))
    return 0


if __name__ == '__main__':
    sys.exit(main(int(sys.argv[1]), sys.argv[2], sys.argv[3]))
