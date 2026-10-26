#!/usr/bin/env python3
"""Where a function is called from, in a RAC2_SAMPLE_PROF file: for the samples with FUNC on their stack, the caller's
source line (addr2line -i: inlined frames too), most frequent first.

    tools/profile/sample_callers.py <file> <FUNC substring> [--exe NAME] [--top N]"""
import argparse
import collections
import subprocess


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("func")
    ap.add_argument("--exe", default="rac2-")
    ap.add_argument("--top", type=int, default=6)
    a = ap.parse_args()
    maps, samples, mode = [], [], None
    for line in open(a.file):
        line = line.rstrip("\n")
        if line == "MAPS":
            mode = "m"
            continue
        if line.startswith("SAMPLES"):
            mode = "s"
            continue
        if mode == "m":
            p = line.split()
            if len(p) >= 6 and "x" in p[1]:
                lo, hi = (int(x, 16) for x in p[0].split("-"))
                maps.append((lo, hi, int(p[2], 16), p[5]))
        elif mode == "s" and line.strip():
            samples.append([int(x, 16) for x in line.split()])
    exe = [m for m in maps if a.exe in m[3].rsplit("/", 1)[-1]]
    path = exe[0][3]

    def off(x):
        for lo, hi, o, _ in exe:
            if lo <= x < hi:
                return x - lo + o
        return None

    offs = sorted({off(x - 1) for s in samples for x in s if off(x - 1) is not None})
    out = subprocess.run(["addr2line", "-f", "-C", "-e", path] + [hex(o) for o in offs], capture_output=True, text=True).stdout.split("\n")
    name = {o: out[2 * i] for i, o in enumerate(offs)}
    c = collections.Counter()
    n = 0
    for s in samples:
        o = [off(x - 1) for x in s]
        o = [x for x in o if x is not None]
        for i, x in enumerate(o):
            if a.func in name.get(x, "") and i + 1 < len(o):
                c[o[i + 1]] += 1
                n += 1
                break
    print(n, "samples with", a.func)
    for x, k in c.most_common(a.top):
        r = subprocess.run(["addr2line", "-i", "-f", "-C", "-e", path, hex(x)], capture_output=True, text=True).stdout
        print("%6.1f%%  %s" % (100.0 * k / max(n, 1), " | ".join(l for l in r.split("\n") if l)[:400]))


if __name__ == "__main__":
    main()
