#!/usr/bin/env python3
"""rac2-native's guided setup (run it through ./setup.sh; on Windows, setup.cmd).

From a fresh clone and your own disc image (Ratchet & Clank: Going Commando, the North American disc SCUS-97268,
v1.01) to the game, on macOS, Linux and Windows:
  1. checks the system and says what to install (Homebrew, the Linux distribution's packages, MSYS2's CLANG64);
  2. checks your disc image;
  3. translates the game's code from your disc into C++ (tools/recomp/recomp.py into build/gen/);
  4. builds the game (build/rac2-native);
  5. writes the new renderer's assets from your disc (assets/generated/mrp);
  6. offers to start the game.

Re-runnable: the build only recompiles what changed, and the recompiler runs again only when the disc or its own
sources (tools/recomp/, tools/codegen/, tools/disc/) changed since it last ran, or when it is forced (--force).
The record of what was made with what is assets/setup-state.json; the disc image's path is in assets/iso-path.txt.

`tools/setup.py --update` fetches the new sources (git, or GitHub's source zip without git) and sets them up, putting
the previous version back when that fails. `tools/setup.py --check` (for play.cmd) changes nothing: it prints what
a setup would redo now, and exits with 10 when that is something (0 when the game is up to date); engine/ missing, not
at the commit this checkout pins, or with local changes is one of those things.

Each run first brings engine/ (the git submodule rac-engine, the engine the native ports share: docs/native.md) to the
commit this checkout pins: git submodule update --init --recursive. A folder without git (GitHub's "Download ZIP", which
never carries the submodule) gets the pinned engine from GitHub instead: the zip says its commit (engine_fetch_zip).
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
DATA_DISCS_FILE = ASSETS_DIR / "data-discs.txt"  # (the data discs: Options > Language's other voices, docs/languages.md)
RECOMP = ROOT / "tools/recomp/recomp.py"
SECTOR = 2048

# The recompiler's sources: a change to any of them (after a git pull) makes the code be translated again.
# the functions the levels repeat written once (the engine's; its docs/codegen.md)
FOLD = ROOT / "engine/tools/codegen/fold_images.py"
RECOMP_SOURCES = ["tools/recomp/**/*", "tools/codegen/**/*", "tools/disc/**/*", "engine/tools/codegen/fold_images.py",
                  *(f"engine/tools/codegen/{n}.py" for n in ("vu2cpp", "vu2cpp_fast", "vu_timing", "r5900dis"))]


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


def prefixes():
    """Where CMake looks for a library that no option places: the system's folders, the Vulkan SDK's and CMAKE_PREFIX_PATH's
    when they are set, and the folder above each bin in PATH."""
    out = ["/usr", "/usr/local", os.environ.get("VULKAN_SDK")] + os.environ.get("CMAKE_PREFIX_PATH", "").split(os.pathsep)
    out += [os.path.dirname(d) for d in os.environ.get("PATH", "").split(os.pathsep) if os.path.basename(d) in ("bin", "sbin")]
    return [Path(p) for p in dict.fromkeys(out) if p]


def vulkan_ok():
    """Vulkan's headers and its loader's library, as CMake's FindVulkan wants them: both. pkg-config alone does not say so, as
    some systems (Arch) keep vulkan.pc in the loader's package and the headers in another."""
    at = prefixes()
    return (any((p / "include/vulkan/vulkan.h").is_file() for p in at)
            and (pkg_config("vulkan") or any(next(p.glob(lib), None) for p in at
                                             for lib in ("lib/libvulkan.so", "lib64/libvulkan.so", "lib/*-linux-gnu/libvulkan.so"))))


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
    ("Vulkan's development files (the headers and the loader)", True, vulkan_ok,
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

# macOS: Homebrew's formulae (README.md); Metal draws (the system's), its shaders compiled when the game starts
MACOS_FORMULAE = ["cmake", "ninja", "sdl3"]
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
    # (tools/windows/toolchain.ps1 says the same before it downloads the tools: this is for a shell with its own)
    bad = re.search(r"[&^;]" if " " in str(ROOT) else r"[&^;(,=]", str(ROOT))
    if bad:
        fail(f"The game's folder has a character the build tools cannot handle: {bad.group()}\n"
             f"    {ROOT}\n"
             f"  Move the game to a folder without it in its path, for example C:\\Games\\rac2-native, then run {SETUP_CMD} again.")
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


def build_home():
    """The folder build/ was configured in, "" when it was not."""
    try:
        with open(BUILD_DIR / "CMakeCache.txt", encoding="utf-8", errors="replace") as f:
            return next((l.split("=", 1)[1].strip() for l in f if l.startswith("CMAKE_HOME_DIRECTORY:")), "")
    except OSError:
        return ""


def moved_here(path):
    """A path remembered from before the game's folder was moved or copied: where that file is now, when it was inside."""
    home = build_home()
    if not home:
        return Path(path)
    try:
        inside = os.path.relpath(path, home)
    except ValueError:  # (Windows: another drive)
        return Path(path)
    here = ROOT / inside
    return here if inside.split(os.sep)[0] != os.pardir and here.is_file() else Path(path)


def known_iso():
    """The disc image the game already uses (RAC2_ISO, or the path in assets/iso-path.txt), or None."""
    if os.environ.get("RAC2_ISO"):
        return Path(os.environ["RAC2_ISO"]).expanduser().resolve()
    try:
        lines = ISO_PATH_FILE.read_text(encoding="utf-8").splitlines()
    except OSError:
        return None
    iso = moved_here(lines[0].strip()) if lines and lines[0].strip() else None
    return iso if iso is not None and iso.is_file() else None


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
        except (EOFError, KeyboardInterrupt):  # (no one there after all: Windows takes NUL for a terminal)
            print()
            fail(f"No disc image given. Run {SETUP_CMD} --iso <path-to-your-iso>")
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
             f"supported for now. Your {region} disc can still give the game its voices: {SETUP_CMD} --iso <the North "
             f"American disc> --data-disc {iso}")
    version = cnf.get("VER", "")
    if version not in SUPPORTED_VERSIONS:
        fail(f"This is version {version or '?'} of the North American disc; the supported one is v1.01.")
    ok(f"Ratchet & Clank: Going Commando, {region} ({serial}, v{version}): {iso}")
    ISO_PATH_FILE.parent.mkdir(parents=True, exist_ok=True)
    ISO_PATH_FILE.write_text(f"{iso}\n", encoding="utf-8")
    return iso


# The data discs: their voices for Options > Language (runtime/kernel/languages.h): the European disc's French, German,
# Spanish and Italian, the Japanese disc's Japanese
DATA_DISCS = {"SCES_516.07": "French, German, Spanish and Italian voices", "SCPS_150.56": "Japanese voices"}


def disc_boot(path):
    cnf = system_cnf(path)
    return None if cnf is None else re.sub(r"^cdrom0:\\?", "", cnf.get("BOOT2", "")).split(";")[0]


def check_data_discs(given, iso):
    """The data discs: the ones given (--data-disc, kept in assets/data-discs.txt), else the ones kept, and the images beside
    the game's disc (the game finds those by itself)."""
    kept = []
    if given:
        for g in given:
            p = Path(g).expanduser().resolve()
            if not p.is_file():
                fail(f"File not found: {p}")
            boot = disc_boot(p)
            if boot not in DATA_DISCS:
                fail(f"{p} is not a data disc of Going Commando (the European SCES-51607 or the Japanese SCPS-15056 disc).")
            kept.append(p)
        DATA_DISCS_FILE.write_text("".join(f"{p}\n" for p in kept), encoding="utf-8")
    else:
        try:
            listed = [l.strip() for l in DATA_DISCS_FILE.read_text(encoding="utf-8").splitlines() if l.strip()]
        except OSError:
            listed = []
        kept = [moved_here(l) for l in listed]
        if [str(p) for p in kept] != listed:  # (the game reads that list)
            DATA_DISCS_FILE.write_text("".join(f"{p}\n" for p in kept), encoding="utf-8")
    seen = set()
    for p in kept + sorted(set(iso.parent.glob("*.iso")) | set(iso.parent.glob("*.ISO"))):
        boot = disc_boot(p) if p.is_file() else None
        if boot in DATA_DISCS and boot not in seen:
            seen.add(boot)
            ok(f"Data disc {KNOWN_DISCS[boot][0]}: {DATA_DISCS[boot]} ({p})")
    if not seen:
        print("  No data disc: the voices in English (the European or Japanese disc adds theirs: --data-disc <image>)")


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


def fold_levels(gen):
    """The levels' folders in gen replaced by the folded ones: the functions they share once, in gen/fold/ (the tool
    writes every function again from them and fails if one differs from the translated one)."""
    folded = BUILD_DIR / "gen.fold"
    shutil.rmtree(folded, ignore_errors=True)
    levels = sorted(p for p in gen.glob("level[0-9][0-9]") if p.is_dir())
    cmd = [sys.executable, str(FOLD), "--out", str(folded), "--parts", "16"] + [str(p) for p in levels]
    print("  Writing the code the levels share once...", flush=True)
    with open(RECOMP_LOG, "a", encoding="utf-8", errors="replace") as log:
        log.write("$ " + " ".join(cmd) + "\n")
        log.flush()
        rc = subprocess.run(cmd, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT).returncode
    if rc or not (folded / "fold/select.cpp").is_file():
        print("".join(open(RECOMP_LOG, encoding="utf-8", errors="replace").readlines()[-10:]))
        fail(f"Writing the levels' code once failed (see above; the full output is in {RECOMP_LOG.relative_to(ROOT)}).")
    for p in levels:
        shutil.rmtree(p)
    for p in sorted(folded.iterdir()):
        shutil.move(str(p), str(gen / p.name))
    shutil.rmtree(folded, ignore_errors=True)


def recompile(iso, jobs):
    """tools/recomp/recomp.py into build/gen/ (through a fresh folder, then synced: see sync_tree)."""
    BUILD_DIR.mkdir(exist_ok=True)
    fresh = BUILD_DIR / "gen.new"
    shutil.rmtree(fresh, ignore_errors=True)
    env = dict(os.environ, RAC2_RECOMP_JOBS=str(jobs))
    cmd = [sys.executable, str(RECOMP), str(iso), str(fresh)]
    print(f"  Translating the game's code ({jobs} processes)...", flush=True)
    with open(RECOMP_LOG, "w", encoding="utf-8", errors="replace") as log:
        log.write("$ " + " ".join(cmd) + "\n")
        log.flush()
        rc = subprocess.run(cmd, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT).returncode
    if rc or not (fresh / "images.cpp").is_file():
        print("".join(open(RECOMP_LOG, encoding="utf-8", errors="replace").readlines()[-30:]))
        fail(f"Translating the game's code failed (see above; the full output is in {RECOMP_LOG.relative_to(ROOT)}).")
    fold_levels(fresh)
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
    with open(log, "a", encoding="utf-8", errors="replace") as f:  # (the paths in it, whatever their letters)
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
    errors = [l.rstrip() for l in open(log, encoding="utf-8", errors="replace") if " error" in l or "Error" in l or "FAILED" in l]
    print("\n".join("    " + l for l in errors[-25:]))
    print(f"  The full output is in {log.relative_to(ROOT)}.")
    return False


MRP_ASSETS = ROOT / "assets" / "generated" / "mrp"  # (docs/formats/level-core.md: the MRP's assets, from the disc)
MRP_ASSETS_VERSION = "6"  # (bumped when the export changes: the assets are written again)


def export_assets(iso, force):
    """The MRP's assets (each level's textures, world -- ties, shrubs, tfrags -- and mobys) written from the disc by rac2-extract."""
    stamp = MRP_ASSETS / "version.txt"
    extract = BUILD_DIR / ("rac2-extract.exe" if WINDOWS else "rac2-extract")
    if not force and stamp.exists() and stamp.read_text().strip() == MRP_ASSETS_VERSION:
        ok("Up to date")
        return
    if not extract.exists():
        fail(f"{extract.relative_to(ROOT)} was not built.")
    MRP_ASSETS.mkdir(parents=True, exist_ok=True)
    stamp.unlink(missing_ok=True)  # (an export that fails half way leaves no stamp over its files)
    r = subprocess.run([str(extract), str(iso), "export", str(MRP_ASSETS)], capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stdout + r.stderr)
        fail("The MRP's assets could not be written from your disc.")
    stamp.write_text(MRP_ASSETS_VERSION + "\n")
    ok(f"Written to {MRP_ASSETS.relative_to(ROOT)}")


def cook_mods():
    """The mods (docs/mods.md): each folder of mods/ cooked into assets/generated/mods/<mod>/, which the game reads; one whose build is
    up to date is not cooked again. False when a mod failed: the game plays without it, and its Mods page says why."""
    mods = ROOT / "mods"
    if not mods.is_dir() or not any(d.is_dir() for d in mods.iterdir()):
        return True  # (none: nothing to say)
    cook = BUILD_DIR / ("rac2-modcook.exe" if WINDOWS else "rac2-modcook")
    print("  The mods:", flush=True)
    if not cook.exists():
        warn(f"{cook.relative_to(ROOT)} was not built: the mods were not prepared.")
        return False
    assets = ROOT / "assets"
    if subprocess.run([str(cook), str(mods), str(assets / "generated" / "mods"), str(assets), str(ROOT / "engine" / "tools")],
                      cwd=ROOT).returncode:
        warn("Not every mod could be prepared (see above): the game plays without those.")
        return False
    ok("Prepared")
    return True


def forget_moved_build():
    """After the game's folder was moved, renamed or copied, build/ still names the old place and CMake refuses it ("The
    current CMakeCache.txt directory is different"): the configurations deleted (the libraries' downloads have their own),
    the next configure makes them again."""
    home = build_home()
    try:
        if not home or os.path.samefile(home, ROOT):
            return
    except OSError:  # (the old place is gone)
        pass
    print(f"  The game's folder was moved (it was {home}): the build is configured again.")
    (BUILD_DIR / "CMakeCache.txt").unlink()
    shutil.rmtree(BUILD_DIR / "CMakeFiles", ignore_errors=True)
    for pattern in ("*-subbuild", "*-build"):
        for d in list((BUILD_DIR / "_deps").glob(pattern)):
            shutil.rmtree(d, ignore_errors=True)


def build(jobs):
    BUILD_DIR.mkdir(exist_ok=True)
    forget_moved_build()
    BUILD_LOG.write_text("")
    cmd = ["cmake", "-S", str(ROOT), "-B", str(BUILD_DIR)]
    if not (BUILD_DIR / "CMakeCache.txt").exists():
        print("  Configuring (this downloads a few libraries the first time)...", flush=True)
        cmd += ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo"]
        # clang where there is one (the compiler the game is checked with; on macOS Apple's is the default)
        if not MACOS and clang_ok():
            cmd += ["-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++"]
    # (said each time: FFmpeg installed after the first setup turns the movies on)
    if movies_available():
        cmd += ["-DRAC2_MOVIES=ON"]
    else:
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
    if WINDOWS:
        runtime_dlls()
    ok(f"Built {EXE.relative_to(ROOT)}")


def cmake_error_detail(log):
    """The last CMake error of the log's last command as one line: its message is wrapped over several indented lines,
    and the one that names the file ("Failed to run objdump on: ...avcodec-63.dll") is not the first."""
    try:
        lines = log.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return ""
    start = max((i for i, l in enumerate(lines) if l.startswith("$ ")), default=0)
    at = max((i for i in range(start, len(lines)) if lines[i].startswith("CMake Error")), default=None)
    if at is None:
        return ""
    body = []
    for l in lines[at + 1:]:
        if not l.strip():  # (CMake leaves a blank line before a path it quotes)
            continue
        if not l[:1].isspace():
            break
        body.append(l.strip())
    return " ".join(body)


def runtime_dlls():
    """Windows: the DLLs the program needs copied beside it again and checked (CMakeLists.txt rac2-runtime-dlls), also
    when the program was up to date: a copy that failed after the link leaves a program that closes at its start with
    0xC0000135 and writes no log (rac1-native-game #251)."""
    if run_logged(["cmake", "--build", str(BUILD_DIR), "--target", "rac2-runtime-dlls"], BUILD_LOG):
        return
    detail = cmake_error_detail(BUILD_LOG)
    if detail:
        print(f"    {detail}")
    fail(f"{EXE.name} was built, but the DLLs it needs could not all be put beside it (see above): it would close at\n"
         "         its start. An antivirus (Windows Security too) may hold one of them: allow the files (or exclude this\n"
         f"         folder: {ROOT}), then run {SETUP_CMD} again.")


# What the build compiles (CMake's inputs): a file newer than the program means a new version (a git pull) that was
# not built yet.
BUILD_INPUTS = ["CMakeLists.txt", "cmake", "src", "runtime", "third_party", "engine"]


def engine_modules_missing():
    """the engine modules this game's CMakeLists.txt takes (RAC_GAME_MODULES) that engine/ does not have: an older copy of
    the engine put there by hand (without git there is no commit to compare)."""
    def names(text, pattern):
        out = set()
        for m in re.finditer(pattern, text):
            out.update(re.sub(r"#.*", "", m.group(1)).split())
        return out
    want = names((ROOT / "CMakeLists.txt").read_text(encoding="utf-8"),
                 r"(?m)^\s*(?:set\(|list\(APPEND )RAC_GAME_MODULES ([^)]*)\)")
    text = re.sub(r"#.*", "", (ROOT / "engine" / "CMakeLists.txt").read_text(encoding="utf-8"))
    have = names(text, r"set\(RAC_ENGINE_MODULES\s([^)]*)\)")
    return sorted(want - have) if have else []


def engine_check():
    """engine/ (the submodule rac-engine, the engine the native ports share): (ok, a line saying its state)."""
    if not (ROOT / "engine" / "CMakeLists.txt").is_file():
        return False, f"engine/ (the shared engine) is missing or empty: run {SETUP_CMD} (git submodule update --init)"
    if not engine_with_git():
        missing = engine_modules_missing()
        if missing:
            return False, (f"engine/ (the shared engine) is older than this version of the game needs (no module {', '.join(missing)}): "
                           "get both with git (git clone --recurse-submodules), not GitHub's source zip")
        stamp = engine_stamp()
        if stamp:
            return True, f"engine/ at {stamp[:12]} (fetched by the setup: this folder is not a git clone)"
        return True, "engine/ present (not a git checkout: as packaged)"
    try:
        st = subprocess.run(["git", "submodule", "status", "engine"], cwd=ROOT, capture_output=True, text=True,
                            check=True).stdout
        dirty = subprocess.run(["git", "status", "--porcelain"], cwd=ROOT / "engine", capture_output=True, text=True,
                               check=True).stdout
    except (OSError, subprocess.CalledProcessError) as e:
        return False, f"engine/: git failed ({e})"
    if not st.strip():
        return False, "engine/ is not a submodule of this checkout"
    state, commit = st[0], st[1:].split()[0]
    if state == "-":
        return False, f"engine/ (the shared engine) is not initialised: run {SETUP_CMD} (git submodule update --init)"
    if state == "+":
        return False, f"engine/ is at {commit[:12]}, not the commit this checkout pins: run {SETUP_CMD} (git submodule update)"
    if state == "U":
        return False, "engine/ has merge conflicts"
    if dirty.strip():
        return False, f"engine/ at {commit[:12]} has local changes (engine work belongs in rac-engine: -DRAC_ENGINE_DIR)"
    # (docs/branches.md: the pin is a release of rac-engine; a warning only, a player cannot change it)
    pin = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "check_engine_pin.py")], cwd=ROOT,
                         capture_output=True, text=True)
    if pin.returncode == 1:
        return True, f"engine/ at {commit[:12]}, unmodified; WARNING: {pin.stderr.strip()}"
    return True, f"engine/ at {commit[:12]}, the commit this checkout pins, unmodified"


# A folder without git (GitHub's "Download ZIP" of a branch, issue #33): the zip has an empty engine/, and an engine
# copied there by hand may be another branch's (the configure then stops at "RAC_GAME_MODULES names 'gs'"): the setup asks GitHub which engine commit the branch pins and downloads it.
ENGINE_REPO = "RAC-Native/rac-engine"
ENGINE_STAMP = ROOT / "engine" / ".setup-engine-commit"  # (the commit the setup unpacked into engine/)


def engine_stamp():
    try:
        return ENGINE_STAMP.read_text().strip() or None
    except OSError:
        return None


def engine_with_git():
    """Whether git keeps engine/: in a clone, except one updated from the source zip because git could not (update_zip)."""
    return (ROOT / ".git").exists() and not load_state().get("zip_over_git")


def source_ref():
    """The commit, branch or tag this folder without git was downloaded from: RAC2_SOURCE_REF, else the commit the zip was
    made from (tools/source-commit.txt, filled by git archive: .gitattributes), else (an older zip) the one the update's zip
    took (setup-state.json), else the folder's name as GitHub's "Download ZIP" makes it ("rac2-native-game-native-1.0":
    the repository's name, then the branch with "/" as "-") matched against the branches; None when unknown."""
    if os.environ.get("RAC2_SOURCE_REF"):
        return os.environ["RAC2_SOURCE_REF"]
    try:
        commit = (ROOT / "tools/source-commit.txt").read_text(encoding="ascii", errors="replace").strip()
        if re.fullmatch(r"[0-9a-f]{40}", commit):
            return commit
    except OSError:
        pass
    ref = load_state().get("source_ref")
    if ref:
        return ref
    prefix = REPO.split("/")[1] + "-"
    if not ROOT.name.startswith(prefix):
        return None
    wanted = ROOT.name[len(prefix):]
    try:
        names = [b.get("name", "") for b in github_get_json("/branches?per_page=100")]
    except Exception:
        return None
    hits = [n for n in names if n.replace("/", "-") == wanted]
    return hits[0] if len(hits) == 1 else None


def engine_fetch_zip():
    """In a folder without git: engine/ brought to the commit the branch pins, from GitHub (public: no login needed). Does nothing when the branch cannot be
    told (a release package, a renamed folder: engine/ is then used as it is)."""
    ref = source_ref()
    if not ref:
        if not (ROOT / "engine" / "CMakeLists.txt").is_file():
            warn("This folder is not a git clone and the setup cannot tell its branch, so it cannot fetch engine/. "
                 "Clone with git (docs/setup.md), or set RAC2_SOURCE_REF to the branch (e.g. native/1.0).")
        return
    import urllib.parse
    try:
        info = github_get_json(f"/contents/engine?ref={urllib.parse.quote(ref, safe='')}")
    except Exception as e:
        if getattr(e, "code", None) == 404:
            return  # (a branch without the engine: main)
        warn(f"Could not ask GitHub which engine {ref} pins ({e}); engine/ is used as it is.")
        return
    pinned = str(info.get("sha") or "") if isinstance(info, dict) and info.get("type") == "submodule" else ""
    if not pinned:
        return
    engine = ROOT / "engine"
    if engine_stamp() == pinned:
        return
    print(f"  engine/: {ref} pins rac-engine {pinned[:12]}; downloading it (this folder is not a git clone)...",
          flush=True)
    import zipfile
    BUILD_DIR.mkdir(exist_ok=True)
    archive = BUILD_DIR / "engine-download.zip"
    unpack = BUILD_DIR / "engine-unpack.tmp"
    shutil.rmtree(unpack, ignore_errors=True)
    try:
        with github_request(f"/zipball/{pinned}", 120, api=f"https://api.github.com/repos/{ENGINE_REPO}") as r, \
                open(archive, "wb") as f:
            shutil.copyfileobj(r, f)
        with zipfile.ZipFile(archive) as zf:
            zf.extractall(unpack)
    except Exception as e:
        archive.unlink(missing_ok=True)
        shutil.rmtree(unpack, ignore_errors=True)
        fail(f"Could not download rac-engine {pinned[:12]} into engine/ ({e}): check your internet connection, then run "
             "the setup again.")
    archive.unlink(missing_ok=True)
    tops = [p for p in unpack.iterdir() if p.is_dir()]
    if len(tops) != 1 or not (tops[0] / "CMakeLists.txt").is_file():
        shutil.rmtree(unpack, ignore_errors=True)
        fail(f"The rac-engine {pinned[:12]} download does not look like the engine; engine/ was not changed.")
    old = BUILD_DIR / "engine-previous"
    shutil.rmtree(old, ignore_errors=True)
    if engine.exists() and any(engine.iterdir()):
        shutil.move(str(engine), str(old))  # (kept once, in case it was someone's own engine work)
        ok(f"The previous engine/ was moved to {old.relative_to(ROOT)}")
    shutil.rmtree(engine, ignore_errors=True)
    shutil.move(str(tops[0]), str(engine))
    shutil.rmtree(unpack, ignore_errors=True)
    ENGINE_STAMP.write_text(pinned + "\n")
    ok(f"engine/ is rac-engine {pinned[:12]}, the commit {ref} pins")


def engine_update():
    """engine/ brought to the commit this checkout pins (in a git checkout; a release package has it already); stops the
    setup when it is not as pinned after that."""
    if engine_with_git():
        try:
            r = subprocess.run(["git", "submodule", "update", "--init", "--recursive"], cwd=ROOT)
        except OSError:
            fail("git is needed to fetch engine/ (the submodule rac-engine, the shared engine): install git.")
        if r.returncode != 0:
            fail("git submodule update --init failed: engine/ (the submodule rac-engine, the shared engine) could not be "
                 "fetched (check your internet connection).")
    else:
        engine_fetch_zip()
    good, line = engine_check()
    if not good:
        fail(line)
    ok(line)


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
    good, line = engine_check()
    if not good:
        return [line]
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
    stamp = MRP_ASSETS / "version.txt"
    try:
        assets_ok = stamp.read_text().strip() == MRP_ASSETS_VERSION
    except OSError:
        assets_ok = False
    if not assets_ok:  # (a setup stopped while writing them, or an update rolled back)
        due.append("the new renderer's assets, written from the disc")
    return due


def play(iso):
    return subprocess.run([str(EXE), str(iso)], cwd=ROOT).returncode


# --- Updating (--update, as rac1-native's) ------------------------------------------------------
# The new sources with git (a clone), or GitHub's source zip (a zip download, or a clone git cannot update), then the
# setup of the new sources in a child process; when that fails, the previous sources and program are put back.

REPO = "RAC-Native/rac2-native-game"
GITHUB_API = f"https://api.github.com/repos/{REPO}"


def github_token():
    """A GitHub token for the API (only tried after an anonymous request was refused: a fork kept private, or the rate
    limit): GH_TOKEN / GITHUB_TOKEN, else the GitHub CLI's login; None without one."""
    for name in ("GH_TOKEN", "GITHUB_TOKEN"):
        if os.environ.get(name):
            return os.environ[name]
    if shutil.which("gh"):
        try:
            r = subprocess.run(["gh", "auth", "token"], capture_output=True, text=True, timeout=10)
            if r.returncode == 0 and r.stdout.strip():
                return r.stdout.strip()
        except (OSError, subprocess.SubprocessError):
            pass
    return None


def github_request(path, timeout, api=None):
    """A GitHub API request (`api`: another repository's API root; default this one's)."""
    import urllib.request
    headers = {"Accept": "application/vnd.github+json", "User-Agent": "rac2-native-setup-update",
               "X-GitHub-Api-Version": "2022-11-28"}
    import urllib.error
    base = api or GITHUB_API
    try:  # (anonymous first: the repository is public, and a stale token would be refused where no token is not)
        return urllib.request.urlopen(urllib.request.Request(base + path, headers=headers), timeout=timeout)
    except urllib.error.HTTPError as e:
        token = github_token()
        if e.code not in (401, 403, 404) or not token:
            raise
        headers["Authorization"] = f"Bearer {token}"
        return urllib.request.urlopen(urllib.request.Request(base + path, headers=headers), timeout=timeout)


def github_get_json(path):
    with github_request(path, 15) as r:
        return json.load(r)


def latest_release_tag():
    """The latest release's tag from GitHub (or from the fetched git tags when offline / rate-limited); None when there
    is no release yet."""
    lookup_error = None
    try:
        tag = str(github_get_json("/releases/latest").get("tag_name") or "").strip()
        if tag:
            return tag
    except Exception as e:  # (404: no release yet; anything else, the check failed: the git tags, else an error)
        if getattr(e, "code", None) != 404:
            lookup_error = e
    if git_problem() is None:
        subprocess.run(["git", "fetch", "--tags", "origin"], cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        out = subprocess.run(["git", "tag", "-l", "v*"], cwd=ROOT, capture_output=True, text=True).stdout.splitlines()
        tags = []
        for t in out:
            m = re.match(r"^v(\d+)\.(\d+)\.(\d+)$", t.strip())
            if m:
                tags.append(((int(m.group(1)), int(m.group(2)), int(m.group(3))), t.strip()))
        if tags:
            return max(tags)[1]
    if lookup_error is not None:
        fail(f"Could not find the latest release on GitHub ({lookup_error}). Your current build was not changed; "
             "try the update again later.")
    return None


# The development channel's branch (docs/branches.md: main has the releases, dev the work in progress)
DEV_BRANCH = "dev"


def update_channel(override):
    """The update channel: --channel when given (and kept for the next updates), else the last one used; stable by
    default. Stable without any release yet: dev, with a note."""
    state = load_state()
    channel = override or state.get("update_channel") or "stable"
    if override and state.get("update_channel") != override:
        state["update_channel"] = override
        save_state(state)
    tag = None
    if channel == "stable":
        tag = latest_release_tag()
        if tag is None:
            warn(f"There is no release yet: updating to the latest commits on {DEV_BRANCH} (the development channel).")
            channel = "development"
    return channel, tag


def wait_for_exe():
    """On Windows, waits briefly for the game to finish exiting before touching rac2-native.exe."""
    if not WINDOWS or not EXE.exists():
        return
    import time
    for _ in range(50):
        try:
            with open(EXE, "ab"):
                return
        except OSError:
            time.sleep(0.1)


def git_problem():
    """Why this folder cannot be updated with git (None: it can): no .git, no 'git' program (a clone on Windows without
    Git installed), or a git that cannot read the clone (for example "dubious ownership")."""
    if not (ROOT / ".git").exists():
        return "this folder is not a git clone"
    if not shutil.which("git"):
        return "'git' is not installed"
    try:
        r = subprocess.run(["git", "rev-parse", "--verify", "-q", "HEAD"], cwd=ROOT, capture_output=True, text=True)
    except OSError as e:
        return f"'git' could not be run ({e})"
    if r.returncode != 0 or not r.stdout.strip():
        why = (r.stderr.strip().splitlines() or ["no commit checked out"])[0]
        return f"git cannot read this clone ({why})"
    return None


def git_out(*cmd):
    return subprocess.run(["git", *cmd], cwd=ROOT, capture_output=True, text=True).stdout.strip()


def update_git(channel, tag):
    """Updates a git clone (`git fetch`, then checks out the release tag or fast-forwards dev, the development channel's
    branch). Returns a restore callback, or None when nothing was changed (another branch)."""
    # (engine/ at another commit than the checkout's is not an edit: an update stopped half-way leaves it so, and the
    # setup brings it along; files edited inside it are kept by git submodule update and told by engine_check)
    if git_out("status", "--porcelain", "--untracked-files=no", "--ignore-submodules=all"):
        fail("Your source files have local changes (git status). They are never overwritten: commit or stash them first.")
    branch = git_out("rev-parse", "--abbrev-ref", "HEAD")
    old_head = git_out("rev-parse", "HEAD")
    if branch not in ("main", DEV_BRANCH, "HEAD"):
        warn(f"This clone is on branch '{branch}' (not main or {DEV_BRANCH}): leaving the branch as it is.")
        return None
    restore_ref = branch if branch != "HEAD" else old_head

    def restore():
        subprocess.run(["git", "checkout", "-q", restore_ref], cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if branch != "HEAD" and old_head:
            subprocess.run(["git", "reset", "--hard", "-q", old_head], cwd=ROOT,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if (ROOT / ".gitmodules").is_file() and \
                subprocess.run(["git", "submodule", "update", "--init", "--recursive"], cwd=ROOT).returncode != 0:
            warn("engine/ could not be put back to the previous version's commit; the next setup does it.")

    if channel == "stable":
        print(f"  Fetching release {tag}...", flush=True)
        if subprocess.run(["git", "fetch", "--tags", "origin"], cwd=ROOT).returncode != 0:
            fail("git fetch failed (check your internet connection). Your current build was not changed.")
        target = git_out("rev-parse", f"{tag}^{{commit}}")
        if not target:
            fail(f"Release tag {tag} was not found in the repository. Your current build was not changed.")
        if target == old_head and branch == "HEAD":
            ok(f"Already at release {tag}.")
            return restore
        if subprocess.run(["git", "checkout", "-q", tag], cwd=ROOT).returncode != 0:
            restore()
            fail(f"Could not check out {tag}. Your current build was not changed.")
        ok(f"Checked out release {tag}.")
        return restore

    dev, origin_dev = DEV_BRANCH, f"origin/{DEV_BRANCH}"
    print(f"  Fetching {dev} from origin...", flush=True)
    if subprocess.run(["git", "fetch", "origin", f"+refs/heads/{dev}:refs/remotes/{origin_dev}"], cwd=ROOT).returncode != 0:
        fail(f"git fetch origin {dev} failed (check your internet connection). Your current build was not changed.")
    new_head = git_out("rev-parse", origin_dev)
    if branch == dev and subprocess.run(["git", "merge-base", "--is-ancestor", old_head, origin_dev], cwd=ROOT).returncode != 0:
        fail(f"This clone has local commits not on {origin_dev}. They are never overwritten.")
    if branch != dev:
        # (from main or a release: main's commits are all on dev, so nothing of the clone's own is left behind there; a
        # local dev branch with commits of its own is never reset)
        if git_out("rev-parse", "--verify", "-q", f"refs/heads/{dev}") and subprocess.run(
                ["git", "merge-base", "--is-ancestor", dev, origin_dev], cwd=ROOT).returncode != 0:
            fail(f"This clone's {dev} branch has local commits not on {origin_dev}. They are never overwritten.")
        if subprocess.run(["git", "checkout", "-B", dev, origin_dev], cwd=ROOT).returncode != 0:
            restore()
            fail(f"Could not switch to {dev}. Your current build was not changed.")
    elif new_head != old_head:
        if subprocess.run(["git", "merge", "--ff-only", origin_dev], cwd=ROOT).returncode != 0:
            restore()
            fail(f"Could not fast-forward {dev}. Your current build was not changed.")
    if new_head == old_head and branch == dev:
        ok(f"Already up to date on {dev} ({new_head[:7]}).")
    else:
        ok(f"Updated to {dev} ({new_head[:7]}).")
    return restore


# (what the source zip never touches: the clone, the setup's own MSYS2, and what is made from the player's disc)
ZIP_PROTECTED = {".git", ".toolchain", "assets", "build", "iso", "work", "extracted", "saves"}


def zip_source_files(root):
    out = {}
    for p in root.rglob("*"):
        if not p.is_file():
            continue
        rel = p.relative_to(root)
        if rel.parts[0] in ZIP_PROTECTED or "__pycache__" in rel.parts:
            continue
        out[rel.as_posix()] = hashlib.sha256(p.read_bytes()).hexdigest()
    return out


def git_index_paths(root):
    """The files a git clone tracks, read from .git/index without git (index versions 2 to 4): {path: (mtime in seconds,
    size)} as git last saw them on disk; None when it cannot be read. (The source zip unpacked over a clone without git
    removes, as a checkout would, the tracked files the new version no longer has, and asks first when a tracked file
    looks edited since: another size or time than git recorded.)"""
    try:
        data = (root / ".git" / "index").read_bytes()
        if data[:4] != b"DIRC":
            return None
        version, count = struct.unpack(">II", data[4:12])
        if version not in (2, 3, 4):
            return None
        pos, prev, out = 12, b"", {}
        for _ in range(count):
            mtime, size = struct.unpack(">I", data[pos + 8:pos + 12])[0], struct.unpack(">I", data[pos + 36:pos + 40])[0]
            flags = struct.unpack(">H", data[pos + 60:pos + 62])[0]
            start = pos + 62 + (2 if version >= 3 and flags & 0x4000 else 0)
            if version == 4:  # (the path: how many bytes of the previous one to drop, then the rest)
                c = data[start]
                start += 1
                drop = c & 127
                while c & 128:
                    c = data[start]
                    start += 1
                    drop = ((drop + 1) << 7) | (c & 127)
                end = data.index(b"\0", start)
                path = prev[:len(prev) - drop] + data[start:end]
                pos = end + 1
            else:
                end = data.index(b"\0", start)
                path = data[start:end]
                pos += ((end - pos) + 8) & ~7
            prev = path
            if (flags >> 12) & 3 == 0:
                out[path.decode("utf-8")] = (mtime, size)
        return out
    except (OSError, ValueError, IndexError, struct.error, UnicodeDecodeError):
        return None


def file_sha256(path):
    try:
        return hashlib.sha256(path.read_bytes()).hexdigest()
    except OSError:
        return None


def update_zip(channel, tag, over_git=False):
    """Updates a zip download (no .git), or a git clone that git cannot update (`over_git`): checks for local
    changes, downloads the archive, unpacks it over ROOT (leaving ZIP_PROTECTED alone), and returns a restore
    callback. A file is deleted only when the previous archive brought it (source_hashes; the first time over a clone:
    when git tracks it), so files of the player's own are never removed."""
    import zipfile
    state = load_state()
    recorded = state.get("source_hashes") or {}
    tracked = git_index_paths(ROOT) if over_git and not recorded else None
    if recorded:
        changed = [rel for rel, h in recorded.items() if file_sha256(ROOT / rel) not in (None, h)]
    else:  # (the first time over a clone: the files that look edited since git last wrote them)
        changed = []
        for rel, (mtime, size) in sorted((tracked or {}).items()):
            try:
                st = (ROOT / rel).stat()
            except OSError:
                continue
            if st.st_size & 0xffffffff != size or int(st.st_mtime) & 0xffffffff != mtime:
                changed.append(rel)
    if changed and not ask(f"{len(changed)} source file(s) have local changes (e.g. {changed[0]}). Overwrite them?", False):
        fail("Local changes were kept; the update was cancelled.")
    if channel == "stable":
        ref, label = tag, f"release {tag}"
    else:
        try:
            sha = str(github_get_json(f"/commits/{DEV_BRANCH}").get("sha") or "").strip()
        except Exception:
            sha = ""
        ref, label = DEV_BRANCH, f"{DEV_BRANCH} ({sha[:7]})" if sha else DEV_BRANCH

    BUILD_DIR.mkdir(exist_ok=True)
    archive = BUILD_DIR / "update-download.zip"
    unpack_dir = BUILD_DIR / "update-unpack.tmp"
    backup_dir = BUILD_DIR / "update-src.bak"
    shutil.rmtree(unpack_dir, ignore_errors=True)
    shutil.rmtree(backup_dir, ignore_errors=True)
    print(f"  Downloading {label}...", flush=True)
    try:
        with github_request(f"/zipball/{ref}", 60) as r, open(archive, "wb") as f:
            shutil.copyfileobj(r, f)
        with zipfile.ZipFile(archive) as zf:
            zf.extractall(unpack_dir)
            if not WINDOWS:  # (extractall drops the Unix modes: ./setup.sh and the tools' scripts stay executable)
                for info in zf.infolist():
                    mode = (info.external_attr >> 16) & 0o777
                    if mode & 0o111 and not info.is_dir():
                        target = unpack_dir / info.filename
                        target.chmod(target.stat().st_mode | (mode & 0o111))
    except Exception as e:
        archive.unlink(missing_ok=True)
        shutil.rmtree(unpack_dir, ignore_errors=True)
        hint = ""
        if getattr(e, "code", None) in (403, 429) and not github_token():
            hint = ("\n         GitHub may be limiting requests without a login: wait an hour, or sign in with the GitHub "
                    "CLI (gh auth login) or set GH_TOKEN, then run the update again.")
        fail(f"Could not download or unpack {label} ({e}). Your current build was not changed.{hint}")
    archive.unlink(missing_ok=True)
    # (each by its name: MSYS2's Python writes paths with / when MSYSTEM is set, in an MSYS2 shell or in Git Bash, but iterdir()'s
    # own hold a \, and relative_to() then finds none of the files inside)
    subdirs = [unpack_dir / d.name for d in unpack_dir.iterdir() if d.is_dir()]
    src_root = subdirs[0] if len(subdirs) == 1 else unpack_dir

    # The source files about to be replaced or removed, backed up
    new_hashes = zip_source_files(src_root)
    new_files = list(new_hashes)
    new_set = set(new_files)
    # (removed: what the previous archive brought and this one no longer has, only inside the archive's folders)
    new_dirs = {rel.split("/", 1)[0] for rel in new_files if "/" in rel}
    removed = [rel for rel in recorded if rel not in new_set and "/" in rel and rel.split("/", 1)[0] in new_dirs
               and rel.split("/", 1)[0] not in ZIP_PROTECTED and (ROOT / rel).is_file()]
    if tracked is not None:  # (the first time over a clone: what git tracks, as a checkout would)
        removed = sorted(rel for rel in tracked if rel not in new_set and rel.split("/", 1)[0] not in ZIP_PROTECTED
                         and (ROOT / rel).is_file())
    old_files = [rel for rel in new_files if (ROOT / rel).is_file()] + removed
    backup_dir.mkdir(parents=True, exist_ok=True)
    for rel in old_files:
        dst = backup_dir / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / rel, dst)
    old_set = set(old_files)

    def restore():
        for rel in new_files:
            if rel not in old_set:
                (ROOT / rel).unlink(missing_ok=True)
        for rel in old_files:
            src = backup_dir / rel
            if src.is_file():
                dst = ROOT / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, dst)
        shutil.rmtree(backup_dir, ignore_errors=True)

    try:
        for rel in removed:
            (ROOT / rel).unlink(missing_ok=True)
        copied = 0
        for rel in new_files:
            dst = ROOT / rel
            # (a file the new version does not change is left as it is, with its time: the build then recompiles
            # only what changed, not everything the archive brought)
            if rel in old_set and file_sha256(dst) == new_hashes[rel]:
                continue
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_root / rel, dst)
            copied += 1
    except OSError as e:
        shutil.rmtree(unpack_dir, ignore_errors=True)
        restore()
        fail(f"Could not unpack the new sources ({e}). Your current build was not changed.")
    shutil.rmtree(unpack_dir, ignore_errors=True)
    state = load_state()
    state["source_hashes"] = {rel: file_sha256(ROOT / rel) for rel in new_files}
    state["source_ref"] = ref  # (engine_fetch_zip: the engine this ref pins)
    if over_git:
        state["zip_over_git"] = True
    save_state(state)
    ok(f"Unpacked {label} ({copied} of its {len(new_files)} files changed, {len(removed)} removed).")
    return restore


def fetch_update(channel, tag):
    """The new sources, with git or the source zip; returns the callback that puts the previous ones back (or None)."""
    if not (ROOT / ".git").exists():
        return update_zip(channel, tag)
    problem = git_problem()
    state = load_state()
    if problem is None and state.get("zip_over_git"):
        # (an earlier update unpacked the source zip over this clone: git sees those files as changes)
        if git_out("status", "--porcelain", "--untracked-files=no", "--ignore-submodules=all"):
            problem = "an earlier update replaced this clone's files from the source zip, so git sees them as changed"
        else:  # (the clone was put back in step with git: git updates it again)
            state.pop("zip_over_git", None)
            state.pop("source_hashes", None)
            save_state(state)
    if problem is None:
        return update_git(channel, tag)
    warn(f"This folder is a git clone, but it cannot be updated with git: {problem}.")
    print(f"      Downloading the {'release' if channel == 'stable' else DEV_BRANCH + ' branch'}'s source zip from GitHub "
          "instead (no git needed): it replaces the source files,\n"
          "      and leaves assets/, build/, .git/ and any file of yours alone. "
          "(To update with git again later: install Git, then\n"
          "      `git fetch` and `git reset --hard origin/dev`, or the release's tag.)", flush=True)
    return update_zip(channel, tag, over_git=True)


def run_update(args):
    """Fetches the update (git or zip), runs the updated setup in a child process while keeping a copy of the current
    program, and rolls back if anything fails."""
    print(color("1", "\nRatchet & Clank: Going Commando (rac2-native) update"))
    wait_for_exe()
    step(1, 2, "Fetching the latest sources")
    channel, tag = update_channel(args.channel)
    print(f"  Channel: {channel}" + (f" (release {tag})" if tag else " (main)"), flush=True)
    exe_bak = EXE.with_name(EXE.name + ".bak")
    state_bak = STATE_FILE.with_name(STATE_FILE.name + ".bak")
    exe_bak.unlink(missing_ok=True)
    state_bak.unlink(missing_ok=True)
    if EXE.is_file():
        shutil.copy2(EXE, exe_bak)
    had_state = STATE_FILE.is_file()
    if had_state:
        shutil.copy2(STATE_FILE, state_bak)
    try:
        restore_sources = fetch_update(channel, tag)
    except SystemExit:
        # (stopped before anything changed: no network, local changes...; the copies are not left behind)
        exe_bak.unlink(missing_ok=True)
        state_bak.unlink(missing_ok=True)
        raise

    step(2, 2, "Setting up the new version")
    child = [sys.executable, str(ROOT / "tools/setup.py"), "--no-play"]
    if args.iso:
        child += ["--iso", args.iso]
    for d in args.data_disc or []:
        child += ["--data-disc", d]
    if args.jobs:
        child += ["-j", str(args.jobs)]
    if args.force:
        child += ["--force"]
    if subprocess.run(child, cwd=ROOT).returncode != 0:
        warn("The update failed: putting the previous version back...")
        if restore_sources is not None:
            restore_sources()
        if state_bak.is_file():
            state_bak.replace(STATE_FILE)
        elif not had_state:
            STATE_FILE.unlink(missing_ok=True)
        # (build/gen/ may hold the new version's code, part of it: the next setup translates it again, ~30 s)
        state = load_state()
        if state.pop("recomp", None) is not None:
            save_state(state)
        if exe_bak.is_file():
            exe_bak.replace(EXE)
        fail(f"The update did not succeed; your previous program was kept. (Run {SETUP_CMD} to rebuild it from the "
             "previous sources.)")
    exe_bak.unlink(missing_ok=True)
    state_bak.unlink(missing_ok=True)
    shutil.rmtree(BUILD_DIR / "update-src.bak", ignore_errors=True)
    iso = known_iso()
    if iso is not None and (args.play or (not args.no_play and ask("Start the game now?", True))):
        sys.exit(play(iso))


def windows_tools():
    """Windows, with setup.cmd's own tools (.toolchain): the script that installs them run again when it is not the one that
    installed these. That is an update's setup: the previous version's setup.cmd ran the previous version's script, and the
    new one may need a package that is not there. Then this setup starts again, as the packages may have replaced Python."""
    tools, script = ROOT / ".toolchain", ROOT / "tools/windows/toolchain.ps1"
    checked = os.environ.pop("RAC2_TOOLS_CHECKED", None)  # (this run is the one started again, below)
    if not WINDOWS or checked or tools.resolve() not in Path(sys.executable).resolve().parents:
        return
    try:
        done = (tools / "toolchain-done.txt").read_text(encoding="ascii", errors="replace").strip().lower()
    except OSError:
        done = ""
    if done == file_sha256(script):
        return
    print("  Checking the tools that build the game (this version may need new ones)...", flush=True)
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(script)], cwd=ROOT)
    if r.returncode:
        fail(f"The tools that build the game could not be brought up to date (see above). Run {SETUP_CMD} again.")
    env = dict(os.environ, RAC2_TOOLS_CHECKED="1")
    again = subprocess.run([sys.executable, str(ROOT / "tools/setup.py"), *sys.argv[1:]], env=env)
    sys.stdout.flush()
    os._exit(again.returncode)  # (at once: this Python's own files may be another version's by now)


# --- main ---------------------------------------------------------------------------------------

def main():
    if "--check" in sys.argv[1:]:  # exit status 10 when a setup is due (what it would redo, one per line)
        due = setup_due()
        print("\n".join(due) if due else "up to date")
        sys.exit(10 if due else 0)
    ap = argparse.ArgumentParser(description="Sets up rac2-native: checks the system and your disc image, translates "
                                             "the game's code from it, and builds the game.")
    ap.add_argument("--iso", help="your disc image (Ratchet & Clank: Going Commando, NTSC-U SCUS-97268 v1.01)")
    ap.add_argument("--data-disc", action="append", metavar="IMAGE",
                    help="the European (SCES-51607) or Japanese (SCPS-15056) disc image, for its voices (Options > Language); "
                         "again for both")
    ap.add_argument("--force", action="store_true", help="translate the game's code again even if it is up to date")
    ap.add_argument("-j", "--jobs", type=int, default=None, help="parallel jobs (the recompiler and the build)")
    ap.add_argument("--no-build", action="store_true", help="skip the build")
    ap.add_argument("--play", action="store_true", help="start the game when the setup finishes without asking")
    ap.add_argument("--no-play", action="store_true", help="do not offer to start the game at the end")
    ap.add_argument("--update", action="store_true",
                    help="update to the latest release (or dev on the development channel), then rebuild what changed")
    ap.add_argument("--channel", choices=("stable", "development"), default=None,
                    help="with --update: the channel to update to, kept for the next updates (default: stable; dev "
                         "while there is no release)")
    ap.add_argument("--mods", action="store_true",
                    help="only prepare the mods in mods/ (docs/mods.md) for the game already built")
    args = ap.parse_args()
    if not args.update:
        windows_tools()
    if args.iso:
        args.iso = str(Path(args.iso).expanduser().resolve())  # (relative to where the user ran the setup)
    if args.data_disc:
        args.data_disc = [str(Path(d).expanduser().resolve()) for d in args.data_disc]
    os.chdir(ROOT)
    if args.update:
        run_update(args)
        return
    if args.mods:
        sys.exit(0 if cook_mods() else 1)
    jobs = args.jobs or default_jobs()

    print(color("1", "\nRatchet & Clank: Going Commando (rac2-native) setup"))
    step(1, 5, "Checking your system")
    check_system()
    engine_update()
    step(2, 5, "Checking your disc image")
    iso = check_disc(args.iso)
    check_data_discs(args.data_disc, iso)
    step(3, 5, "Translating the game's code from your disc")
    prepare_code(iso, args.force, jobs)
    step(4, 5, "Building the game")
    if args.no_build:
        if not EXE.exists():
            fail(f"--no-build, but {EXE.relative_to(ROOT)} does not exist yet.")
        if WINDOWS:
            runtime_dlls()
        ok("Skipped (--no-build)")
    else:
        build(jobs)
    step(5, 5, "Writing the new renderer's assets from your disc")
    export_assets(iso, args.force)
    cook_mods()  # (after the assets, which the textures' cooker reads)

    print(color("1;32", "\nAll done: Ratchet & Clank: Going Commando is ready."))
    if WINDOWS:
        print(f"To play, double-click play.cmd, or run this from {ROOT}:\n    build\\rac2-native.exe \"{iso}\"\n")
    else:
        print(f"To play, run this from {ROOT}:\n    ./build/rac2-native '{iso}'\n")
    if args.play or (not args.no_play and ask("Start the game now?", True)):
        sys.exit(play(iso))


if __name__ == "__main__":
    main()
