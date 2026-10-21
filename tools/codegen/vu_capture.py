#!/usr/bin/env python3
# (developers) Captures the VU micro programs the game starts, to extend tools/codegen/vu/vu<n>.txt:
#
#   vu_capture.py <rac2-boot> <iso> <out dir> [-j N] [level ...]      (default: every level, 4 at a time)
#
# Each level is played headless for 4400 vsyncs with varied input (RAC2_WARP); the programs that ran on the
# interpreter (no port yet) are dumped (RAC2_VU0/VU1_DUMP_IMAGES), and the runs are merged into <out dir>/vu0, vu1.
# Then, from the repository's root:
#   RAC2_VU_IMAGES=<out dir> python3 tools/recomp/recomp.py <iso> build/gen     (a check: the ports build and run)
#   python3 tools/codegen/vu_manifest.py make <iso> 1 <out dir>/vu1 tools/codegen/vu/vu1.txt   (and unit 0)
# Start from the current manifest's images (vu_manifest.py build) merged in, so that nothing already known is lost.
import glob
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

PAD = "1000:cross,1010:-,1200:triangle,1210:-,1400:cross,1410:-,2900:rl,2980:-"
MOVES = ("3000:lu 3040:lu+cross 3050:lu 3100:rr 3150:ll 3250:square 3260:- 3270:square 3280:- 3300:circle 3400:- "
         "3450:rr+ld 3550:lr+cross 3560:lr 3650:circle+ll 3800:ru 3850:rd 3900:lu+r1 4000:lu+circle 4100:- 4150:rl+ld 4180:-")


def pad_script():
    s = PAD
    for k in range(5):
        for e in MOVES.split():
            t, b = e.split(":")
            s += ",%d:%s" % (int(t) + k * 1200, b)
    return s


def run_level(boot, iso, out, level):
    d = os.path.join(out, "runs", "%02d" % level)
    for u in ("vu0", "vu1", "saves"):
        os.makedirs(os.path.join(d, u), exist_ok=True)
    env = dict(os.environ, RAC2_NO_AUDIO="1", RAC2_WARP=str(level), RAC2_VU_FALLBACK="1",
               RAC2_VU0_DUMP_IMAGES=os.path.join(d, "vu0"), RAC2_VU1_DUMP_IMAGES=os.path.join(d, "vu1"),
               RAC2_SAVE_DIR=os.path.join(d, "saves"), RAC2_PAD_SCRIPT=pad_script())
    with open(os.path.join(d, "run.log"), "w") as log:
        r = subprocess.run([boot, iso, "--frames", "4400"], env=env, stdout=log, stderr=subprocess.STDOUT)
    print("level %2d: exit %d, vu0 %d, vu1 %d new images" % (level, r.returncode, len(glob.glob(os.path.join(d, "vu0", "img_*"))),
                                                             len(glob.glob(os.path.join(d, "vu1", "img_*")))), flush=True)


def merge(out, unit, dirs):
    o = os.path.join(out, "vu%d" % unit)
    os.makedirs(o, exist_ok=True)
    starts, covers = [], {}
    p = os.path.join(o, "starts.txt")
    if os.path.exists(p):
        starts = [l.strip() for l in open(p) if l.strip()]
    for f in glob.glob(os.path.join(o, "cover_*.txt")):
        covers[os.path.basename(f)] = {l.strip() for l in open(f) if l.strip()}
    for d in dirs:
        for f in glob.glob(os.path.join(d, "img_*.bin")):
            t = os.path.join(o, os.path.basename(f))
            if not os.path.exists(t):
                shutil.copy(f, t)
        p = os.path.join(d, "starts.txt")
        if os.path.exists(p):
            starts += [l.strip() for l in open(p) if l.strip() and l.strip() not in starts]
        for f in glob.glob(os.path.join(d, "cover_*.txt")):
            covers.setdefault(os.path.basename(f), set()).update(l.strip() for l in open(f) if l.strip())
    with open(os.path.join(o, "starts.txt"), "w") as f:
        f.write("".join(l + "\n" for l in starts))
    for n, s in covers.items():
        with open(os.path.join(o, n), "w") as f:
            f.write("".join(l + "\n" for l in sorted(s)))
    print("vu%d: %d images, %d starts" % (unit, len(glob.glob(os.path.join(o, "img_*.bin"))), len(starts)))


def main(a):
    if len(a) < 3:
        sys.exit("usage: vu_capture.py <rac2-boot> <iso> <out dir> [-j N] [level ...]")
    boot, iso, out = (os.path.abspath(x) for x in a[:3])
    rest, jobs = a[3:], 4
    if rest[:1] == ["-j"]:
        jobs, rest = int(rest[1]), rest[2:]
    levels = [int(x) for x in rest] or list(range(27))
    with ThreadPoolExecutor(jobs) as ex:
        list(ex.map(lambda l: run_level(boot, iso, out, l), levels))
    for unit in (0, 1):
        merge(out, unit, [os.path.join(out, "runs", "%02d" % l, "vu%d" % unit) for l in levels])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
