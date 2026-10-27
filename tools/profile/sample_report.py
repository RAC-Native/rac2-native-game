#!/usr/bin/env python3
"""The report of a RAC2_SAMPLE_PROF file (src/profiler/sample_prof.cpp): the functions by their own samples (self) and by
the samples they are on the stack of (total), symbolised with addr2line from the run's /proc/self/maps.

    tools/profile/sample_report.py <file> [--top N] [--under FUNC] [--children FUNC]

--under FUNC: only the samples whose stack holds a function containing FUNC (its callees' report).
--children FUNC: the samples under FUNC (its outermost frame) split by the function it called (the dispatch's own frames,
rc::call and the ports' trampolines, skipped), and FUNC's own."""
import argparse
import collections
import subprocess
import sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("--under", default=None)
    ap.add_argument("--stacks", type=int, default=0, help="print that many of the counted samples' stacks")
    ap.add_argument("--children", default=None)
    a = ap.parse_args()
    maps, samples, header = [], [], ""
    with open(a.file) as f:
        mode = None
        for line in f:
            line = line.rstrip("\n")
            if line == "MAPS":
                mode = "maps"
                continue
            if line.startswith("SAMPLES "):
                header, mode = line, "samples"
                continue
            if mode == "maps":
                p = line.split()
                if len(p) >= 6 and "x" in p[1]:
                    lo, hi = (int(x, 16) for x in p[0].split("-"))
                    maps.append((lo, hi, int(p[2], 16), p[5]))
            elif mode == "samples" and line.strip():
                samples.append([int(x, 16) for x in line.split()])
    # every address -> (module, its offset in the file)
    def where(addr):
        for lo, hi, off, path in maps:
            if lo <= addr < hi:
                return path, addr - lo + off
        return None, addr
    by_mod = collections.defaultdict(set)
    for s in samples:
        for addr in s:
            path, off = where(addr - 1)
            if path:
                by_mod[path].add(off)
    names = {}
    for path, offs in by_mod.items():
        offs = sorted(offs)
        try:
            out = subprocess.run(["addr2line", "-f", "-C", "-e", path] + [hex(o) for o in offs], capture_output=True, text=True).stdout.split("\n")
        except OSError:
            out = []
        for i, o in enumerate(offs):
            fn = out[2 * i] if 2 * i < len(out) else "??"
            names[(path, o)] = fn if fn != "??" else path.rsplit("/", 1)[-1] + "+" + hex(o)
    def name(addr):
        path, off = where(addr - 1)
        return names.get((path, off), hex(addr))
    selfc, totalc, childc = collections.Counter(), collections.Counter(), collections.Counter()
    hop = ("rac2::rc::call(", "rac2_ctx_trampoline", "site<", "rc::lookup", "port_trampoline", "check_trampoline")
    n = 0
    for s in samples:
        # (the handler's own frames: backtrace, the signal trampoline)
        frames = [name(x) for x in s]
        while frames and ("on_signal" in frames[0] or "backtrace" in frames[0] or "__restore_rt" in frames[0] or "sigaction" in frames[0] or frames[0].startswith("libc.so")):
            frames.pop(0)
        if not frames:
            continue
        if a.under and not any(a.under in f for f in frames):
            continue
        n += 1
        if n <= a.stacks:
            print("--- stack")
            for f in frames[:24]:
                print("    " + f[:150])
        selfc[frames[0]] += 1
        if a.children:
            at = [i for i, f in enumerate(frames) if a.children in f]
            if at:
                i = at[-1] - 1
                while i >= 0 and any(h in frames[i] for h in hop):
                    i -= 1
                childc[frames[i] if i >= 0 else "(itself)"] += 1
        for f in set(frames):
            totalc[f] += 1
    print(header, "-", n, "samples counted" + (" under " + a.under if a.under else ""))
    print("\n== self")
    for f, c in selfc.most_common(a.top):
        print("%6.1f%%  %s" % (100.0 * c / max(n, 1), f[:160]))
    if a.children:
        m = sum(childc.values())
        print("\n== under %s (%d samples, %.1f%%), by its callee" % (a.children, m, 100.0 * m / max(n, 1)))
        for f, c in childc.most_common(a.top):
            print("%6.1f%%  %s" % (100.0 * c / max(n, 1), f[:160]))
    print("\n== total")
    for f, c in totalc.most_common(a.top):
        print("%6.1f%%  %s" % (100.0 * c / max(n, 1), f[:160]))


if __name__ == "__main__":
    sys.exit(main())
