#!/usr/bin/env python3
"""rac2-native's guided setup (run it through ./setup.sh; on Windows, setup.cmd).

From a fresh clone and your own disc image (Ratchet & Clank: Going Commando, the North American disc SCUS-97268,
v1.01) to the game, on macOS, Linux and Windows:
  1. checks the system and says what to install (Homebrew, the Linux distribution's packages, MSYS2's CLANG64);
  2. checks your disc image;
  3. translates the game's code from your disc into C++ (tools/recomp/recomp.py into build/gen/);
  4. builds the game (build/rac2-native);
  5. offers to start the game.

Re-runnable: the build only recompiles what changed, and the recompiler runs again only when the disc or its own
sources (tools/recomp/, tools/codegen/, tools/disc/) changed since it last ran, or when it is forced (--force).
The record of what was made with what is assets/setup-state.json; the disc image's path is in assets/iso-path.txt.

`tools/setup.py --check` (for play.cmd) changes nothing: it prints what a setup would redo now, and exits with 10
when that is something (0 when the game is up to date).
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == "nt"  # (a native Windows Python: MSYS2's CLANG64 / UCRT64 one, or python.org's)
MACOS = sys.platform == "darwin"
SETUP_CMD = "setup.cmd" if WINDOWS else "./setup.sh"  # (what the messages tell the player to run)
BUILD_DIR = ROOT / "build"
EXE = BUILD_DIR / ("rac2-native.exe" if WINDOWS else "rac2-native")
GEN_DIR = BUILD_DIR / "gen"  # (CMakeLists.txt RAC2_GEN_DIR: the recompiler's output, never in the repository)
ASSETS_DIR = ROOT / "assets"
STATE_FILE = ASSETS_DIR / "setup-state.json"
ISO_PATH_FILE = ASSETS_DIR / "iso-path.txt"  # (the disc image the game is started with: play.cmd reads it)
RECOMP = ROOT / "tools/recomp/recomp.py"
SECTOR = 2048

# The recompiler's sources: a change to any of them (after a git pull) makes the code be translated again.
RECOMP_SOURCES = ["tools/recomp/**/*", "tools/codegen/**/*", "tools/disc/**/*"]


def enable_windows_colors():
    """The console's escape sequences (Windows 10 and newer); False when they cannot be turned on."""
    try:
        import ctypes
        kernel32 = ctypes.windll.kernel32
        handle = kernel32.GetStdHandle(-11)  # STD_OUTPUT_HANDLE
        mode = ctypes.c_uint32()
        return bool(kernel32.GetConsoleMode(handle, ctypes.byref(mode))) and \
            bool(kernel32.SetConsoleMode(handle, mode.value | 0x0004))  # ENABLE_VIRTUAL_TERMINAL_PROCESSING
    except (AttributeError, OSError):
        return False


USE_COLOR = sys.stdout.isatty() and (not WINDOWS or enable_windows_colors())


def disable_windows_quick_edit():
    """The console's QuickEdit mode off while the setup works, back on when it ends (atexit): with it, a click in the
    window starts a text selection and every program writing to the console (this script, the build) waits until the
    selection ends - the setup looks frozen. At the end it is back, to copy a message."""
    try:
        import atexit
        import ctypes
        kernel32 = ctypes.windll.kernel32
        handle = kernel32.GetStdHandle(-10)  # STD_INPUT_HANDLE
        mode = ctypes.c_uint32()
        if not kernel32.GetConsoleMode(handle, ctypes.byref(mode)):
            return
        # ENABLE_EXTENDED_FLAGS (0x80) set for ENABLE_QUICK_EDIT_MODE's bit (0x40) to be taken
        if kernel32.SetConsoleMode(handle, (mode.value | 0x0080) & ~0x0040):
            atexit.register(lambda: kernel32.SetConsoleMode(handle, mode.value | 0x0080))
    except (AttributeError, OSError):
        pass


if WINDOWS:
    disable_windows_quick_edit()


def color(code, text):
    return f"\033[{code}m{text}\033[0m" if USE_COLOR else text


def step(n, total, msg):
    print("\n" + color("1;36", f"[{n}/{total}] {msg}"), flush=True)


def ok(msg):
    print(color("32", f"  OK  {msg}"), flush=True)


def warn(msg):
    print(color("33", f"  !   {msg}"), flush=True)


def fail(msg):
    print(color("1;31", f"  ERROR  {msg}"), flush=True)
    sys.exit(1)


def ask(question, default):
    """A yes / no question; False when there is no one to answer it."""
    if not sys.stdin.isatty():
        return False
    try:
        reply = input(f"  {question} {'[Y/n]' if default else '[y/N]'} ").strip().lower()
    except (EOFError, KeyboardInterrupt):
        print()
        return False
    return default if not reply else reply.startswith("y")


# --- 1. The system ------------------------------------------------------------------------------

def detect_distro():
    data = {}
    try:
        for line in Path("/etc/os-release").read_text().splitlines():
            if "=" in line:
                k, v = line.split("=", 1)
                data[k] = v.strip('"').lower()
    except OSError:
        return None
    ids = [data.get("ID", "")] + data.get("ID_LIKE", "").split()
    for family, names in (("debian", ("debian", "ubuntu")), ("fedora", ("fedora", "rhel", "centos")),
                          ("arch", ("arch",))):
        if any(i in names for i in ids):
            return family
    return None


def pkg_config(*modules):
    if not shutil.which("pkg-config"):
        return False
    return subprocess.run(["pkg-config", "--exists", *modules], stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL).returncode == 0


def has_header(*paths):
    return any(Path("/usr/include", p).exists() for p in paths)


def cmake_ok():
    if not shutil.which("cmake"):
        return False
    try:
        ver = subprocess.check_output(["cmake", "--version"], text=True).split()[2]
        return tuple(int(x) for x in ver.split(".")[:2]) >= (3, 24)
    except (subprocess.SubprocessError, ValueError, IndexError):
        return False


def compiler_version(name):
    """(is clang, major version) of a C++ compiler in PATH, or None."""
    path = shutil.which(name)
    if not path:
        return None
    try:
        out = subprocess.check_output([path, "--version"], text=True)
        ver = int(subprocess.check_output([path, "-dumpversion"], text=True).strip().split(".")[0])
    except (subprocess.SubprocessError, ValueError, OSError):
        return None
    return "clang" in out.lower(), ver


def clang_ok():
    v = compiler_version("clang++")
    return v is not None and v[1] >= 15


def compiler_ok():
    """A C++20 compiler: clang 15+ (the one the game is built and checked with), or GCC 13+."""
    if clang_ok():
        return True
    for name in ("c++", "g++"):
        v = compiler_version(name)
        if v is not None and v[1] >= (15 if v[0] else 13):
            return True
    return False


def vulkan_driver_ok():
    """A Vulkan driver (an ICD's manifest where the loader looks for it): Mesa's, or a GPU vendor's."""
    dirs = ["/usr/share/vulkan/icd.d", "/etc/vulkan/icd.d", "/usr/local/share/vulkan/icd.d"]
    return any(Path(d).is_dir() and any(Path(d).glob("*.json")) for d in dirs)


def avcodec_ok():
    return pkg_config("libavcodec", "libavutil") or has_header("libavcodec/avcodec.h")


def movies_available():
    """FFmpeg's libavcodec, for the movies (CMakeLists.txt RAC2_MOVIES)."""
    if MACOS:
        return subprocess.run(["brew", "list", "--formula", "ffmpeg"], stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL).returncode == 0
    return pkg_config("libavcodec", "libavutil") if WINDOWS else avcodec_ok()


# (what, required, check, packages on Debian / Ubuntu, Fedora, Arch)
DEPENDENCIES = [
    ("CMake 3.24 or newer", True, cmake_ok, "cmake", "cmake", "cmake"),
    ("Ninja (the build tool)", True, lambda: shutil.which("ninja") is not None, "ninja-build", "ninja-build", "ninja"),
    ("clang 15 or newer (or GCC 13+)", True, compiler_ok, "clang lld", "clang lld", "clang lld"),
    ("pkg-config", True, lambda: shutil.which("pkg-config") is not None, "pkg-config", "pkgconf-pkg-config", "pkgconf"),
    ("the Vulkan development files", True, lambda: pkg_config("vulkan") or has_header("vulkan/vulkan.h"),
     "libvulkan-dev", "vulkan-loader-devel vulkan-headers", "vulkan-icd-loader vulkan-headers"),
    ("glslc (the shader compiler)", True, lambda: shutil.which("glslc") is not None, "glslc", "glslc", "shaderc"),
    ("SDL3's development files (the window, the sound, the gamepads)", True, lambda: pkg_config("sdl3"),
     "libsdl3-dev", "SDL3-devel", "sdl3"),
    ("FFmpeg's libavcodec (optional: plays the game's movies)", False, avcodec_ok,
     "libavcodec-dev", "libavcodec-free-devel", "ffmpeg"),
    ("a Vulkan driver (optional for the build: the game needs one to run)", False, vulkan_driver_ok,
     "mesa-vulkan-drivers", "mesa-vulkan-drivers", "vulkan-radeon"),
]
INSTALL = {"debian": "sudo apt install", "fedora": "sudo dnf install", "arch": "sudo pacman -S --needed"}
DISTRO_NAME = {"debian": "Debian / Ubuntu", "fedora": "Fedora", "arch": "Arch"}

# macOS: Homebrew's formulae (README.md); Vulkan through MoltenVK
MACOS_FORMULAE = ["cmake", "ninja", "molten-vk", "vulkan-loader", "vulkan-headers", "glslang", "shaderc", "sdl3"]
MACOS_OPTIONAL = ["ffmpeg"]  # (the movies)

# Windows: the MSYS2 CLANG64 environment's packages (tools/windows/toolchain.ps1 installs them for setup.cmd). The
# Vulkan driver is the GPU's own (Windows' graphics driver).
WINDOWS_DEPENDENCIES = [
    ("CMake 3.24 or newer", True, cmake_ok, "mingw-w64-clang-x86_64-cmake"),
    ("clang (the compiler)", True, compiler_ok, "mingw-w64-clang-x86_64-clang"),
    ("Ninja (the build tool)", True, lambda: shutil.which("ninja") is not None, "mingw-w64-clang-x86_64-ninja"),
    ("pkg-config", True, lambda: shutil.which("pkg-config") is not None, "mingw-w64-clang-x86_64-pkgconf"),
    ("the Vulkan headers and loader", True, lambda: pkg_config("vulkan"),
     "mingw-w64-clang-x86_64-vulkan-headers mingw-w64-clang-x86_64-vulkan-loader"),
    ("glslc (the shader compiler)", True, lambda: shutil.which("glslc") is not None, "mingw-w64-clang-x86_64-shaderc"),
    ("SDL3", True, lambda: pkg_config("sdl3"), "mingw-w64-clang-x86_64-sdl3"),
    ("FFmpeg's libavcodec (optional: plays the game's movies)", False, lambda: pkg_config("libavcodec", "libavutil"),
     "mingw-w64-clang-x86_64-ffmpeg"),
]


def report(missing_req, missing_opt):
    for dep in missing_opt:
        warn(f"Not found: {dep[0]}.")
    if not missing_req:
        ok("Everything needed to build the game is installed.")
    for dep in missing_req:
        print(color("1;31", f"  Missing: {dep[0]}"))


def check_system_windows():
    missing_req, missing_opt = [], []
    for dep in WINDOWS_DEPENDENCIES:
        if not dep[2]():
            (missing_req if dep[1] else missing_opt).append(dep)
    report(missing_req, missing_opt)
    wanted = missing_req + missing_opt
    if wanted:
        cmd = "pacman -S --needed " + " ".join(dep[3] for dep in wanted)
        print("\n  With MSYS2 (https://www.msys2.org), in its CLANG64 shell:\n    " + color("1", cmd) +
              "\n  then run the setup from that shell (or run setup.cmd from a normal window: it prepares its own).")
    if missing_req:
        print(f"\n  Then run {SETUP_CMD} again.")
        sys.exit(1)


def check_system_macos():
    if not shutil.which("brew"):
        fail("The setup needs Homebrew (https://brew.sh) to install the game's libraries. Install it, then run "
             f"{SETUP_CMD} again.")
    r = subprocess.run(["brew", "list", "--formula", "-1"], capture_output=True, text=True)
    installed = set(r.stdout.split())
    missing_req = [f for f in MACOS_FORMULAE if f not in installed]
    missing_opt = [f for f in MACOS_OPTIONAL if f not in installed]
    if not shutil.which("clang++"):
        fail("No C++ compiler: install Apple's command line tools (xcode-select --install), then run "
             f"{SETUP_CMD} again.")
    if "ffmpeg" in missing_opt:
        warn("Not found: FFmpeg (optional: plays the game's movies).")
    if not missing_req:
        ok("Everything needed to build the game is installed.")
        return
    for f in missing_req:
        print(color("1;31", f"  Missing: {f}"))
    cmd = "brew install " + " ".join(missing_req + missing_opt)
    print(f"\n  To install them:\n    {color('1', cmd)}")
    if ask("Run this command now?", True) and subprocess.run(cmd, shell=True).returncode == 0:
        ok("Installed.")
        return
    print(f"\n  Then run {SETUP_CMD} again.")
    sys.exit(1)


def check_system():
    if WINDOWS:
        check_system_windows()
        return
    if MACOS:
        check_system_macos()
        return
    distro = detect_distro()
    column = {"debian": 3, "fedora": 4, "arch": 5}.get(distro)
    missing_req, missing_opt = [], []
    for dep in DEPENDENCIES:
        if not dep[2]():
            (missing_req if dep[1] else missing_opt).append(dep)
    report(missing_req, missing_opt)
    wanted = missing_req + missing_opt
    if not wanted:
        return
    if column is None:
        print(f"\n  Install them with your distribution's package manager, then run {SETUP_CMD} again.")
    else:
        cmd = f"{INSTALL[distro]} " + " ".join(dep[column] for dep in wanted)
        print(f"\n  To install {'them' if len(wanted) > 1 else 'it'} on {DISTRO_NAME[distro]}:\n    {color('1', cmd)}")
        if missing_req and ask("Run this command now (it asks for your password)?", False):
            if subprocess.run(cmd, shell=True).returncode == 0:
                missing_req = [d for d in missing_req if not d[2]()]
                if not missing_req:
                    ok("Installed.")
                    return
            fail(f"Something is still missing. Install it and run {SETUP_CMD} again.")
    if missing_req:
        print(f"\n  Then run {SETUP_CMD} again.")
        sys.exit(1)


# --- 2. The disc image --------------------------------------------------------------------------

def iso_root_files(path):
    """{name: (start, size)} in bytes of the files in the disc image's root directory; None when it is not an ISO 9660
    image."""
    try:
        with open(path, "rb") as f:
            f.seek(16 * SECTOR)
            pvd = f.read(SECTOR)
            if len(pvd) < SECTOR or pvd[1:6] != b"CD001":
                return None
            lba, size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
            f.seek(lba * SECTOR)
            data = f.read(min(size, 64 * SECTOR))
    except OSError:
        return None
    out, off = {}, 0
    while off < len(data):
        ln = data[off]
        if ln == 0:  # (records do not cross sector boundaries)
            off = (off // SECTOR + 1) * SECTOR
            continue
        rec = data[off:off + ln]
        name = rec[33:33 + rec[32]].split(b";")[0].decode(errors="replace")
        out[name] = (struct.unpack_from("<I", rec, 2)[0] * SECTOR, struct.unpack_from("<I", rec, 10)[0])
        off += ln
    return out


def system_cnf(path):
    """SYSTEM.CNF's keys (BOOT2, VER ...), or None when the image has none (not a PS2 disc)."""
    files = iso_root_files(path)
    if not files or "SYSTEM.CNF" not in files:
        return None
    start, size = files["SYSTEM.CNF"]
    with open(path, "rb") as f:
        f.seek(start)
        text = f.read(min(size, 4096)).decode("ascii", "replace")
    kv = {}
    for line in text.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            kv[k.strip()] = v.strip()
    return kv


# Going Commando's releases, by their boot executable: (serial, region, supported). The ports are written against the
# North American disc, v1.01 (tools/disc/rac2disc.py SUPPORTED).
KNOWN_DISCS = {
    "SCUS_972.68": ("SCUS-97268", "NTSC-U", True),
    "SCES_516.07": ("SCES-51607", "PAL", False),
    "SCPS_150.56": ("SCPS-15056", "NTSC-J", False),
}
SUPPORTED_VERSIONS = {"1.01"}


def known_iso():
    """The disc image the game already uses (RAC2_ISO, or the path in assets/iso-path.txt), or None."""
    if os.environ.get("RAC2_ISO"):
        return Path(os.environ["RAC2_ISO"]).expanduser().resolve()
    try:
        lines = ISO_PATH_FILE.read_text(encoding="utf-8").splitlines()
    except OSError:
        return None
    if lines and Path(lines[0].strip()).is_file():
        return Path(lines[0].strip())
    return None


def find_iso(arg):
    if arg:
        return Path(arg).expanduser().resolve()
    iso = known_iso()
    if iso is not None:
        return iso
    if not sys.stdin.isatty():
        fail(f"No disc image given. Run {SETUP_CMD} --iso <path-to-your-iso>")
    print("  Where is your Ratchet & Clank: Going Commando disc image (NTSC-U SCUS-97268)?")
    while True:
        try:
            val = input("  Path to the .iso file: ").strip().strip("'\"")
        except (EOFError, KeyboardInterrupt):
            print()
            sys.exit(1)
        if val:
            p = Path(val).expanduser().resolve()
            if p.is_file():
                return p
            print(f"  File not found: {p}")


def check_disc(arg):
    iso = find_iso(arg)
    if not iso.is_file():
        fail(f"File not found: {iso}")
    cnf = system_cnf(iso)
    if cnf is None:
        fail(f"{iso} is not a PlayStation 2 disc image (an ISO 9660 image with a SYSTEM.CNF).\n"
             "         Use a plain .iso dump of your disc, not a compressed one (.chd, .cso, .gz) or a .bin/.cue pair.")
    boot = re.sub(r"^cdrom0:\\?", "", cnf.get("BOOT2", "")).split(";")[0]
    if boot not in KNOWN_DISCS:
        fail(f"{iso} is another game ({boot or 'no boot executable'}), not Ratchet & Clank: Going Commando.")
    serial, region, supported = KNOWN_DISCS[boot]
    if not supported:
        fail(f"This is Going Commando's {region} disc ({serial}). Only the North American disc, SCUS-97268, is "
             "supported for now.")
    version = cnf.get("VER", "")
    if version not in SUPPORTED_VERSIONS:
        fail(f"This is version {version or '?'} of the North American disc; the supported one is v1.01.")
    ok(f"Ratchet & Clank: Going Commando, {region} ({serial}, v{version}): {iso}")
    ISO_PATH_FILE.parent.mkdir(parents=True, exist_ok=True)
    ISO_PATH_FILE.write_text(f"{iso}\n", encoding="utf-8")
    return iso


def disc_fingerprint(iso):
    cnf = system_cnf(iso) or {}
    return f"{cnf.get('BOOT2', '')}:{cnf.get('VER', '')}:{iso.stat().st_size}"


# --- 3. The game's code, from the disc ----------------------------------------------------------

def sources_files(patterns):
    return sorted({p for pat in patterns for p in ROOT.glob(pat) if p.is_file() and "__pycache__" not in p.parts})


def sources_fingerprint(patterns):
    h = hashlib.sha256()
    # (the path always with /, the bytes as they are (.gitattributes: LF everywhere): the same fingerprint on every
    # system)
    for p in sources_files(patterns):
        h.update(p.relative_to(ROOT).as_posix().encode() + b"\0" + p.read_bytes() + b"\0")
    return h.hexdigest()


def load_state():
    try:
        return json.loads(STATE_FILE.read_text())
    except (OSError, ValueError):
        return {}


def save_state(state):
    STATE_FILE.parent.mkdir(parents=True, exist_ok=True)
    STATE_FILE.write_text(json.dumps(state, indent=2) + "\n")


def recomp_fingerprint(iso):
    return f"{disc_fingerprint(iso)}:{sources_fingerprint(RECOMP_SOURCES)}"


def recomp_current(iso, state):
    return state.get("recomp") == recomp_fingerprint(iso) and (GEN_DIR / "images.cpp").is_file()


RECOMP_LOG = BUILD_DIR / "setup-recomp.log"


def sync_tree(src, dst):
    """dst made the same as src, file by file: an unchanged file is left as it is, with its time (the build then
    recompiles only what changed), and a file src no longer has is removed (CMake compiles every .cpp there)."""
    keep = set()
    for p in src.rglob("*"):
        if not p.is_file():
            continue
        rel = p.relative_to(src)
        keep.add(rel)
        target = dst / rel
        try:
            same = target.stat().st_size == p.stat().st_size and target.read_bytes() == p.read_bytes()
        except OSError:
            same = False
        if not same:
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(p, target)
    for p in sorted(dst.rglob("*"), reverse=True):
        if p.is_file() and p.relative_to(dst) not in keep:
            p.unlink()
        elif p.is_dir() and not any(p.iterdir()):
            p.rmdir()


def recompile(iso, jobs):
    """tools/recomp/recomp.py into build/gen/ (through a fresh folder, then synced: see sync_tree)."""
    BUILD_DIR.mkdir(exist_ok=True)
    fresh = BUILD_DIR / "gen.new"
    shutil.rmtree(fresh, ignore_errors=True)
    env = dict(os.environ, RAC2_RECOMP_JOBS=str(jobs))
    cmd = [sys.executable, str(RECOMP), str(iso), str(fresh)]
    print(f"  Translating the game's code ({jobs} processes)...", flush=True)
    with open(RECOMP_LOG, "w") as log:
        log.write("$ " + " ".join(cmd) + "\n")
        log.flush()
        rc = subprocess.run(cmd, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT).returncode
    if rc or not (fresh / "images.cpp").is_file():
        print("".join(open(RECOMP_LOG, errors="replace").readlines()[-30:]))
        fail(f"Translating the game's code failed (see above; the full output is in {RECOMP_LOG.relative_to(ROOT)}).")
    GEN_DIR.mkdir(exist_ok=True)
    sync_tree(fresh, GEN_DIR)
    shutil.rmtree(fresh, ignore_errors=True)
    count = sum(1 for _ in GEN_DIR.rglob("*.cpp"))
    ok(f"Wrote {count} source files into {GEN_DIR.relative_to(ROOT)}/")


def prepare_code(iso, forced, jobs):
    state = load_state()
    if not forced and recomp_current(iso, state):
        ok("The game's code: up to date")
        return
    state.pop("recomp", None)
    save_state(state)
    recompile(iso, jobs)
    state["recomp"] = recomp_fingerprint(iso)
    save_state(state)


# --- 4. The build -------------------------------------------------------------------------------

def available_memory_kb():
    if WINDOWS:
        import ctypes

        class MemoryStatus(ctypes.Structure):
            _fields_ = [("dwLength", ctypes.c_uint32), ("dwMemoryLoad", ctypes.c_uint32),
                        ("ullTotalPhys", ctypes.c_uint64), ("ullAvailPhys", ctypes.c_uint64),
                        ("ullTotalPageFile", ctypes.c_uint64), ("ullAvailPageFile", ctypes.c_uint64),
                        ("ullTotalVirtual", ctypes.c_uint64), ("ullAvailVirtual", ctypes.c_uint64),
                        ("ullAvailExtendedVirtual", ctypes.c_uint64)]
        st = MemoryStatus()
        st.dwLength = ctypes.sizeof(MemoryStatus)
        if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(st)):
            raise OSError("GlobalMemoryStatusEx")
        return st.ullAvailPhys // 1024
    if MACOS:
        return int(subprocess.check_output(["sysctl", "-n", "hw.memsize"], text=True)) // 1024
    for line in Path("/proc/meminfo").read_text().splitlines():
        if line.startswith("MemAvailable:"):
            return int(line.split()[1])
    raise OSError("no MemAvailable")


def default_jobs():
    """One compile job per core, but no more than one per GB of available memory (the generated code's biggest
    files take about that much to compile)."""
    jobs = os.cpu_count() or 2
    try:
        jobs = min(jobs, max(1, available_memory_kb() // (1024 * 1024)))
    except (OSError, ValueError, AttributeError, subprocess.SubprocessError):
        pass
    return max(1, jobs)


BUILD_LOG = BUILD_DIR / "setup-build.log"


def run_logged(cmd, log):
    """Runs a build command with its output in `log`, showing only its progress; on failure, the errors."""
    with open(log, "a") as f:
        f.write("$ " + " ".join(cmd) + "\n")
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        shown = ""
        for line in proc.stdout:
            f.write(line)
            n = re.match(r"\[(\d+)/(\d+)\]", line)  # (Ninja's progress: [done/total])
            pct = str(int(n.group(1)) * 100 // max(1, int(n.group(2)))) if n else ""
            if pct and pct != shown:
                shown = pct
                if USE_COLOR:
                    print(f"\r  {shown:>3}%", end="", flush=True)
        if USE_COLOR and shown:
            print()
        if proc.wait() == 0:
            return True
    errors = [l.rstrip() for l in open(log, errors="replace") if " error" in l or "Error" in l or "FAILED" in l]
    print("\n".join("    " + l for l in errors[-25:]))
    print(f"  The full output is in {log.relative_to(ROOT)}.")
    return False


def build(jobs):
    BUILD_DIR.mkdir(exist_ok=True)
    BUILD_LOG.write_text("")
    cmd = ["cmake", "-S", str(ROOT), "-B", str(BUILD_DIR)]
    if not (BUILD_DIR / "CMakeCache.txt").exists():
        print("  Configuring (this downloads a few libraries the first time)...", flush=True)
        cmd += ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo"]
        # clang where there is one (the compiler the game is checked with; on macOS Apple's is the default)
        if not MACOS and clang_ok():
            cmd += ["-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++"]
        if not movies_available():
            warn("Building without the movies (FFmpeg's libavcodec is not installed).")
            cmd += ["-DRAC2_MOVIES=OFF"]
    # (configured again each time: the generated code's files are found at configure time)
    if not run_logged(cmd, BUILD_LOG):
        fail(f"CMake could not configure the build (see above). If a library is missing, install it and run "
             f"{SETUP_CMD} again.")
    print(f"  Compiling with {jobs} parallel jobs (the first build takes several minutes)...", flush=True)
    if not run_logged(["cmake", "--build", str(BUILD_DIR), "-j", str(jobs)], BUILD_LOG):
        fail("The build failed (see above).")
    if not EXE.exists():
        fail(f"{EXE} is missing after the build, although the build finished.\n"
             "         An antivirus (Windows Security too) may have removed it: look in its protection history, allow\n"
             f"         the file (or exclude this folder: {ROOT}), then run {SETUP_CMD} again.")
    ok(f"Built {EXE.relative_to(ROOT)}")


# What the build compiles (CMake's inputs): a file newer than the program means a new version (a git pull) that was
# not built yet.
BUILD_INPUTS = ["CMakeLists.txt", "cmake", "src", "runtime", "third_party"]


def newest_mtime(paths):
    newest = 0.0
    stack = [ROOT / p for p in paths]
    while stack:
        p = stack.pop()
        try:
            if p.is_dir():
                stack.extend(p.iterdir())
            else:
                newest = max(newest, p.stat().st_mtime)
        except OSError:
            pass
    return newest


def setup_due():
    """What a setup would redo now, without doing it ([] when the game is up to date): for play.cmd and
    ./setup.sh --check."""
    if not EXE.exists():
        return ["the game is not built yet"]
    iso = known_iso()
    if iso is None or not iso.is_file():
        return ["the disc image is not set up"]
    due = []
    if not recomp_current(iso, load_state()):
        due.append("the game's code, translated from the disc")
    if newest_mtime(BUILD_INPUTS) > EXE.stat().st_mtime:
        due.append("the game's program (its sources are newer)")
    return due


def play(iso):
    return subprocess.run([str(EXE), str(iso)], cwd=ROOT).returncode


# --- main ---------------------------------------------------------------------------------------

def main():
    if sys.argv[1:] == ["--check"]:  # exit status 10 when a setup is due (what it would redo, one per line)
        due = setup_due()
        print("\n".join(due) if due else "up to date")
        sys.exit(10 if due else 0)
    ap = argparse.ArgumentParser(description="Sets up rac2-native: checks the system and your disc image, translates "
                                             "the game's code from it, and builds the game.")
    ap.add_argument("--iso", help="your disc image (Ratchet & Clank: Going Commando, NTSC-U SCUS-97268 v1.01)")
    ap.add_argument("--force", action="store_true", help="translate the game's code again even if it is up to date")
    ap.add_argument("-j", "--jobs", type=int, default=None, help="parallel jobs (the recompiler and the build)")
    ap.add_argument("--no-build", action="store_true", help="skip the build")
    ap.add_argument("--play", action="store_true", help="start the game when the setup finishes without asking")
    ap.add_argument("--no-play", action="store_true", help="do not offer to start the game at the end")
    args = ap.parse_args()
    if args.iso:
        args.iso = str(Path(args.iso).expanduser().resolve())  # (relative to where the user ran the setup)
    os.chdir(ROOT)
    jobs = args.jobs or default_jobs()

    print(color("1", "\nRatchet & Clank: Going Commando (rac2-native) setup"))
    step(1, 4, "Checking your system")
    check_system()
    step(2, 4, "Checking your disc image")
    iso = check_disc(args.iso)
    step(3, 4, "Translating the game's code from your disc")
    prepare_code(iso, args.force, jobs)
    step(4, 4, "Building the game")
    if args.no_build:
        if not EXE.exists():
            fail(f"--no-build, but {EXE.relative_to(ROOT)} does not exist yet.")
        ok("Skipped (--no-build)")
    else:
        build(jobs)

    print(color("1;32", "\nAll done: Ratchet & Clank: Going Commando is ready."))
    if WINDOWS:
        print(f"To play, double-click play.cmd, or run this from {ROOT}:\n    build\\rac2-native.exe \"{iso}\"\n")
    else:
        print(f"To play, run this from {ROOT}:\n    ./build/rac2-native '{iso}'\n")
    if args.play or (not args.no_play and ask("Start the game now?", True)):
        sys.exit(play(iso))


if __name__ == "__main__":
    main()
