#!/usr/bin/env python3
"""Behaviour traces (RAC2_BEHAV_TRACE, src/host/behav_trace.h; docs/verify.md): one summarised, or two compared frame by frame,
field by field -- the first frame, entity and field that differ, then how many frames differ.

  verify_trace.py <trace>                       a summary: frames, levels, mobys, sound commands
  (a trace: .r2bt, or compressed .r2bt.zst -- read through the zstd command -- or .r2bt.gz)
  verify_trace.py <golden> <candidate> [--float-eps E] [--max N]
      exit 0: the same (floats bit for bit unless --float-eps); 1: they differ (the first N differences printed, 10 by default)
"""
import argparse
import gzip
import struct
import subprocess
import sys

MAGIC = b"R2BT"
HEAD = struct.Struct("<QIiiiIi" "3f3f3f" "III" "b4BBH" "f" "3f9f" "II" "II")
MOBY = struct.Struct("<hhHHbb4BH3f3fff")
SOUND = struct.Struct("<Ii6I")
HEAD_FIELDS = (["vsync", "frame", "level", "overlay", "game_mode", "rng", "bolts"] + ["hero.pos.%s" % c for c in "xyz"] +
               ["hero.rot.%s" % c for c in "xyz"] + ["hero.vel.%s" % c for c in "xyz"] + ["hero.nanotech", "hero.item", "hero.ammo"] +
               ["hero.moby_state"] + ["hero.anim[%d]" % k for k in range(4)] + ["_pad1", "_pad2", "hero.anim_pos"] +
               ["camera.pos.%s" % c for c in "xyz"] + ["camera.row%d.%s" % (r, c) for r in range(3) for c in "xyz"] +
               ["view.tan_x", "view.tan_y", "mobys", "sounds"])
MOBY_FIELDS = (["class", "uid", "slot", "flags", "state", "group"] + ["anim[%d]" % k for k in range(4)] + ["_pad"] +
               ["pos.%s" % c for c in "xyz"] + ["rot.%s" % c for c in "xyz"] + ["scale", "anim_pos"])
SOUND_FIELDS = ["id", "reply"] + ["arg%d" % k for k in range(6)]
assert len(HEAD_FIELDS) == len(HEAD.unpack(bytes(HEAD.size))) and HEAD.size == 156
assert MOBY.size == 48 and SOUND.size == 32


def load(path):
    if path.endswith(".zst"):
        return subprocess.run(["zstd", "-dc", path], check=True, capture_output=True).stdout
    if path.endswith(".gz"):
        with gzip.open(path, "rb") as f:
            return f.read()
    with open(path, "rb") as f:
        return f.read()


def frames(path):
    data = load(path)
    if data[:4] != MAGIC:
        raise SystemExit("%s: not an R2BT trace" % path)
    version = struct.unpack_from("<I", data, 4)[0]
    if version != 1:
        raise SystemExit("%s: R2BT version %d (this reads 1)" % (path, version))
    at = 16
    while at + HEAD.size <= len(data):
        h = HEAD.unpack_from(data, at)
        at += HEAD.size
        nm, ns = h[-2], h[-1]
        if at + nm * MOBY.size + ns * SOUND.size > len(data):
            break  # (a frame cut short: the run stopped while writing it)
        mobys = [MOBY.unpack_from(data, at + i * MOBY.size) for i in range(nm)]
        at += nm * MOBY.size
        sounds = [SOUND.unpack_from(data, at + i * SOUND.size) for i in range(ns)]
        at += ns * SOUND.size
        yield h, mobys, sounds


def same(a, b, eps):
    if isinstance(a, float):
        if eps == 0.0:
            return struct.pack("<f", a) == struct.pack("<f", b)
        if a != a and b != b:
            return True
        return abs(a - b) <= eps
    return a == b


def describe(h):
    return "vsync %d (game frame %d, level %d, overlay %d)" % (h[0], h[1], h[2], h[3])


def summary(path):
    n = 0
    levels = {}
    mobys_max = sounds = 0
    first = last = None
    for h, m, s in frames(path):
        n += 1
        first = first or h
        last = h
        levels.setdefault(h[3], [h[0], h[0]])[1] = h[0]
        mobys_max = max(mobys_max, len(m))
        sounds += len(s)
    print("%s: %d frames" % (path, n), "" if first is None else "(vsyncs %d .. %d)" % (first[0], last[0]))
    for o, (a, b) in sorted(levels.items(), key=lambda kv: kv[1][0]):
        print("  overlay %s: vsyncs %d .. %d" % ({-1: "front", -2: "none"}.get(o, "level%02d" % o), a, b))
    print("  at most %d mobys a frame, %d sound commands" % (mobys_max, sounds))


def compare(golden, cand, eps, max_out):
    diffs = []
    frames_bad = 0
    n = 0
    ga, ca = frames(golden), frames(cand)
    while True:
        g = next(ga, None)
        c = next(ca, None)
        if g is None or c is None:
            if g is not None or c is not None:
                diffs.append("the traces end apart: %s has more frames (from %s)" % (golden if g else cand, describe((g or c)[0])))
                frames_bad += 1
            break
        n += 1
        (gh, gm, gs), (ch, cm, cs) = g, c
        bad = []
        for name, a, b in zip(HEAD_FIELDS, gh, ch):
            if not same(a, b, eps):
                bad.append("%s: %r -> %r" % (name, a, b))
        for i, (x, y) in enumerate(zip(gm, cm)):
            for name, a, b in zip(MOBY_FIELDS, x, y):
                if not same(a, b, eps):
                    bad.append("moby %d (class %d uid %d slot %d) %s: %r -> %r" % (i, x[0], x[1], x[2], name, a, b))
                    break
        for i, (x, y) in enumerate(zip(gs, cs)):
            for name, a, b in zip(SOUND_FIELDS, x, y):
                if not same(a, b, eps):
                    bad.append("sound %d (command 0x%x) %s: %r -> %r" % (i, x[0], name, a, b))
                    break
        if bad:
            frames_bad += 1
            for b in bad:
                if len(diffs) < max_out:
                    diffs.append("%s: %s" % (describe(gh), b))
    if frames_bad == 0:
        print("OK: %d frames the same%s" % (n, "" if eps == 0.0 else " (floats within %g)" % eps))
        return 0
    print("DIFFERENT: %d of %d frames" % (frames_bad, n))
    for d in diffs:
        print("  " + d)
    return 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("golden")
    ap.add_argument("candidate", nargs="?")
    ap.add_argument("--float-eps", type=float, default=0.0)
    ap.add_argument("--max", type=int, default=10)
    a = ap.parse_args()
    if a.candidate is None:
        summary(a.golden)
        return 0
    return compare(a.golden, a.candidate, a.float_eps, a.max)


if __name__ == "__main__":
    sys.exit(main())
