#!/usr/bin/env python3
"""The verification tours (docs/verify.md): scripted-pad runs that boot and reach every level, each with a behaviour trace
(RAC2_BEHAV_TRACE) and a few pictures, one at a time through tools/test/run_guarded.sh; then, with --golden, each trace compared
with that directory's (tools/test/verify_trace.py).

  run_tours.py --out DIR [--bin build/rac2-boot] [--assets DIR] [--iso PATH] [--tours boot,1,2,...] [--golden DIR] [--keep-going]

The tours: `boot` (no warp: the front end, a new game, Aranos -- level 0 -- to vsync 6,600) and levels 1 .. 26 by RAC2_WARP to vsync
5,000 (level 17 to 4,500: it hangs the GPU from 4,650 on; level 18 left out: it hangs the GPU). --software 17,18: those levels' whole
tours on Mesa's software Vulkan driver (VK_DRIVER_FILES, lavapipe) at 1280 x 360, as tours 17-sw, 18-sw. Each run: an empty memory card of its own, the
scripted pad (tools/test/pad_scripted_run.txt), RAC2_VCLOCK=1, the MRP's frame at 2560 x 720 (32:9), the original graphics (no
RAC2_LOD / RAC2_AO). Out: DIR/<tour>.r2bt.zst (zstd when it is installed, else .gz), DIR/<tour>/picture_*.png, DIR/<tour>.log.

Before each run: no game of these tours may still run. During a run: the game's own GPU memory (its DRM clients' drm-total-gtt /
drm-total-vram in /proc/<pid>/fdinfo, every 2 s; not the card's counters, which count the desktop's and other sessions' too: on
the shared iGPU they moved with everything else) must stay under --gpu-max MB (4096, GTT and VRAM together), else the run is
killed and the tours stop; its peak is in the tour's line. A run past its time is killed with its whole process group: no game is
left running.
"""
import argparse
import glob
import gzip
import os
import shutil
import signal
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
LEVELS = [l for l in range(1, 27) if l != 18]


def tours_all():
    return ["boot"] + [str(l) for l in LEVELS]


def frames_of(tour, software):
    # (level 17 on the GPU to 4,500: it hangs the GPU from 4,650 on, and a run past 4,600 took the desktop down once; on the software
    # driver the whole tour)
    return 6600 if tour == "boot" else 4500 if tour == "17" and not software else 5000


def pictures_of(tour):
    return (1200, 1200) if tour == "boot" else (3600, 400)  # (the first, then every)


_UNITS = {"B": 1, "KiB": 1 << 10, "MiB": 1 << 20, "GiB": 1 << 30}


def gpu_mem(pids):
    """the GPU memory (GTT, VRAM, in MB) the processes' DRM clients hold, each client once (/proc/<pid>/fdinfo: drm-total-*, else
    the older drm-memory-*); None when none of them has one"""
    seen, gtt, vram = set(), 0, 0
    for pid in pids:
        for f in glob.glob("/proc/%d/fdinfo/*" % pid):
            try:
                fields = dict(l.split(":", 1) for l in open(f).read().splitlines() if l.startswith("drm-"))
            except (OSError, ValueError):
                continue
            key = (fields.get("drm-pdev", "").strip(), fields.get("drm-client-id", "").strip())
            if not key[1] or key in seen:
                continue
            seen.add(key)

            def size(kind):
                v = fields.get("drm-total-" + kind, fields.get("drm-memory-" + kind, "0")).split()
                return int(v[0]) * _UNITS.get(v[1] if len(v) > 1 else "B", 1) if v else 0
            gtt += size("gtt")
            vram += size("vram")
    return (gtt >> 20, vram >> 20) if seen else None


def ours_running(out):
    """the pids of games still running from these tours' directories"""
    pids = []
    for d in glob.glob("/proc/[0-9]*"):
        try:
            if open(d + "/comm").read().strip() == "rac2-boot" and os.readlink(d + "/cwd").startswith(out):
                pids.append(int(d[6:]))
        except OSError:
            continue
    return pids


def compress(path):
    if shutil.which("zstd"):
        subprocess.run(["zstd", "-q", "-19", "-T4", "-f", "--rm", path, "-o", path + ".zst"], check=True)
        return path + ".zst"
    with open(path, "rb") as f, gzip.open(path + ".gz", "wb", 9) as g:
        shutil.copyfileobj(f, g)
    os.remove(path)
    return path + ".gz"


def pictures_to_png(d):
    try:
        from PIL import Image
    except ImportError:
        return
    for p in glob.glob(os.path.join(d, "*.ppm")):
        Image.open(p).save(p[:-4] + ".png", optimize=True)
        os.remove(p)


def run_tour(tour, a):
    software = tour.endswith("-sw")
    level = tour[:-3] if software else tour
    work = os.path.join(a.out, tour)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, "saves"))
    os.makedirs(os.path.join(work, "pics"))
    os.symlink(a.assets, os.path.join(work, "assets"))  # (the game reads assets/generated/mrp from where it runs)
    trace = os.path.join(a.out, tour + ".r2bt")
    for old in glob.glob(trace + "*"):
        os.remove(old)
    first, every = pictures_of(level)
    pad = open(os.path.join(ROOT, "tools/test/pad_scripted_run.txt")).read().strip()
    env = {
        "RAC2_SAVE_DIR": os.path.join(work, "saves"), "RAC2_VCLOCK": "1", "RAC2_GPU_GS": "1", "RAC2_RENDERER": "mrp",
        "RAC2_MRP_OUTPUT": "2560x720" if not software else "1280x360", "RAC2_ASPECT": "3.5556", "RAC2_PAD_SCRIPT": pad, "RAC2_BEHAV_TRACE": trace,
        "RAC2_DUMP_PICTURE": os.path.join(work, "pics"), "RAC2_DUMP_FROM": str(first), "RAC2_DUMP_EVERY": str(every),
    }
    if level != "boot":
        env["RAC2_WARP"] = level
    if software:  # (Mesa's software Vulkan driver: no GPU to hang)
        env["VK_DRIVER_FILES"] = a.software_icd
    log = os.path.join(a.out, tour + ".log")
    cmd = [os.path.join(ROOT, "tools/test/run_guarded.sh"), log, "env"] + ["%s=%s" % kv for kv in env.items()] + [
        os.path.abspath(a.bin), a.iso, "--frames", str(frames_of(level, software))]
    t0 = time.time()
    p = subprocess.Popen(cmd, cwd=work, start_new_session=True)  # (its own process group: killed whole past its time)
    limit = a.timeout * (8 if software else 1)
    peak = None
    rc = None
    while rc is None:
        try:
            rc = p.wait(timeout=2)
        except subprocess.TimeoutExpired:
            mem = gpu_mem(ours_running(work))
            if mem is not None:
                peak = mem if peak is None or sum(mem) > sum(peak) else peak
                if sum(mem) > a.gpu_max:
                    os.killpg(p.pid, signal.SIGKILL)
                    p.wait()
                    rc = "GPU memory: GTT %d / VRAM %d MB, over %d MB" % (mem + (a.gpu_max,))
            if rc is None and time.time() - t0 > limit:
                os.killpg(p.pid, signal.SIGKILL)
                p.wait()
                rc = "timeout"
    pictures_to_png(os.path.join(work, "pics"))
    shutil.rmtree(os.path.join(work, "saves"), ignore_errors=True)
    os.remove(os.path.join(work, "assets"))
    out = compress(trace) if os.path.exists(trace) else None
    return rc, out, time.time() - t0, peak


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--bin", default=os.path.join(ROOT, "build/rac2-boot"))
    ap.add_argument("--assets", default=os.path.join(ROOT, "assets"), help="the assets directory (setup.py's: the disc, generated/)")
    ap.add_argument("--iso", default=None, help="the disc image (default: the assets' iso-path.txt, else iso/*.iso)")
    ap.add_argument("--tours", default=",".join(tours_all()))
    ap.add_argument("--golden", default=None, help="a directory of traces to compare with (verify_trace.py)")
    ap.add_argument("--gpu-max", type=int, default=4096, help="the game's own GPU memory past which its run is killed (MB)")
    ap.add_argument("--timeout", type=int, default=1500, help="a run's seconds (eight times that on the software driver)")
    ap.add_argument("--software", default="", help="levels whose tours also run on the software Vulkan driver at 1280 x 360, as tour "
                    "<level>-sw (17: its whole tour; 18)")
    ap.add_argument("--software-icd", default="/usr/share/vulkan/icd.d/lvp_icd.json")
    ap.add_argument("--keep-going", action="store_true", help="on past a tour that failed (a crash, a different trace)")
    a = ap.parse_args()
    a.assets = os.path.realpath(a.assets)
    if a.iso is None:
        p = os.path.join(a.assets, "iso-path.txt")
        a.iso = open(p).read().strip() if os.path.exists(p) else (glob.glob(os.path.join(a.assets, "iso/*.iso")) or [""])[0]
    a.iso = os.path.abspath(a.iso)
    a.out = os.path.abspath(a.out)
    os.makedirs(a.out, exist_ok=True)
    tours = [t.strip() for t in a.tours.split(",") if t.strip()]
    tours += [t.strip() + "-sw" for t in a.software.split(",") if t.strip()]
    if "18" in tours:
        raise SystemExit("level 18 hangs the GPU: only on the software driver (--software 18, tour 18-sw)")
    results = []
    for tour in tours:
        left = ours_running(a.out)
        if left:
            print("STOP: a game of these tours still runs (pids %s)" % left, flush=True)
            results.append((tour, "stopped: a game left", ""))
            break
        rc, trace, secs, peak = run_tour(tour, a)
        verdict = "run %s" % ("ok" if rc == 0 else "FAILED (%s)" % rc)
        ok = rc == 0 and trace is not None
        if ok and a.golden:
            g = sorted(glob.glob(os.path.join(a.golden, tour + ".r2bt*")))
            if not g:
                verdict += ", no golden trace"
            else:
                v = subprocess.run([sys.executable, os.path.join(ROOT, "tools/test/verify_trace.py"), g[0], trace], capture_output=True, text=True)
                verdict += ", trace " + ("the same" if v.returncode == 0 else "DIFFERENT")
                ok = v.returncode == 0
                if not ok:
                    print(v.stdout, flush=True)
        print("[tour] %-4s %s (%.0f s; its GPU memory at most: %s)" % (tour, verdict, secs, "GTT %d / VRAM %d MB" % peak if peak else "-"), flush=True)
        results.append((tour, verdict, trace or ""))
        if isinstance(rc, str) and rc.startswith("GPU memory"):
            print("STOP: the run's GPU memory went past --gpu-max", flush=True)
            break
        if not ok and not a.keep_going:
            break
    bad = [r for r in results if "FAILED" in r[1] or "DIFFERENT" in r[1] or "stopped" in r[1]]
    print("[tours] %d run, %d failed or different" % (len(results), len(bad)))
    return 1 if bad or len(results) < len(tours) else 0


if __name__ == "__main__":
    sys.exit(main())
