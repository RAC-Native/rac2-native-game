"""The setup's own code (tools/setup.py) on small made-up folders: no game data, nothing downloaded.
From the repository's root: python3 tests/setup/test_setup.py (needs CMake and a C++ compiler)."""
import contextlib
import io
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import setup  # noqa: E402


def quiet():
    return contextlib.redirect_stdout(io.StringIO())


class TempFolder(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name).resolve()

    def use(self, root):
        build = root / "build"
        self.patch(ROOT=root, BUILD_DIR=build, GEN_DIR=build / "gen", RECOMP_LOG=build / "setup-recomp.log",
                   BUILD_LOG=build / "setup-build.log", EXE=build / "game")

    def patch(self, **values):
        for name, value in values.items():
            p = mock.patch.object(setup, name, value)
            p.start()
            self.addCleanup(p.stop)


class Logs(TempFolder):
    """A disc path with letters outside Windows' code page: open() without an encoding, as there, is cp1252."""

    def setUp(self):
        super().setUp()
        self.use(self.dir)
        real = io.open

        def windows_open(file, mode="r", buffering=-1, encoding=None, *rest, **more):
            if encoding is None and "b" not in mode:
                encoding = "cp1252"
            return real(file, mode, buffering, encoding, *rest, **more)
        self.patch_open = mock.patch("builtins.open", windows_open)
        self.patch_open.start()
        self.addCleanup(self.patch_open.stop)

    def test_translation(self):
        iso = self.dir / "Zażółć 日本.iso"

        def run(cmd, **more):
            out = Path(cmd[3])
            out.mkdir(parents=True)
            (out / "images.cpp").write_text("//\n")
            return subprocess.CompletedProcess(cmd, 0)
        self.patch(fold_levels=lambda gen: None)
        with mock.patch.object(setup.subprocess, "run", run), quiet():
            setup.recompile(iso, 1)
        self.assertTrue((self.dir / "build/gen/images.cpp").is_file())
        self.assertIn("日本", (self.dir / "build/setup-recomp.log").read_text(encoding="utf-8"))

    def test_build_command(self):
        (self.dir / "build").mkdir()
        log = self.dir / "build/setup-build.log"
        with quiet():
            self.assertTrue(setup.run_logged([sys.executable, "-c", "print('ok')", "日本"], log))
            self.assertFalse(setup.run_logged([sys.executable, "-c", "raise SystemExit(1)", "日本"], log))


class Mods(TempFolder):
    """--mods and the setup's last step: a stand-in for rac2-modcook."""

    def setUp(self):
        super().setUp()
        self.use(self.dir)
        self.patch(WINDOWS=False)

    def cook(self, code=0):
        with quiet() as out, mock.patch.object(setup.subprocess, "run") as run:
            run.return_value.returncode = code
            done = setup.cook_mods()
        return done, run.call_args, out.getvalue()

    def test_no_mods(self):
        self.assertEqual(self.cook(), (True, None, ""))
        (self.dir / "mods").mkdir()
        self.assertEqual(self.cook(), (True, None, ""))

    def test_cooked(self):
        (self.dir / "mods/one").mkdir(parents=True)
        done, call, out = self.cook()
        self.assertEqual((done, call), (False, None))  # (not built)
        self.assertIn("rac2-modcook was not built", out)
        (self.dir / "build").mkdir()
        (self.dir / "build/rac2-modcook").touch()
        done, call, _ = self.cook()
        self.assertTrue(done)
        self.assertEqual(call.args[0], [str(self.dir / p) for p in
                                        ("build/rac2-modcook", "mods", "assets/generated/mods", "assets", "engine/tools")])
        done, _, out = self.cook(1)
        self.assertFalse(done)
        self.assertIn("plays without those", out)


class Build(TempFolder):
    """build(), on a small CMake project with a library fetched as the game's are."""

    def setUp(self):
        super().setUp()
        lib = self.dir / "lib"
        lib.mkdir()
        (lib / "CMakeLists.txt").write_text("project(lib NONE)\n")
        self.old = self.dir / "old"
        self.old.mkdir()
        (self.old / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.24)\nproject(game CXX)\ninclude(FetchContent)\n"
            'option(RAC2_MOVIES "" ON)\nfile(WRITE "${CMAKE_BINARY_DIR}/movies.txt" "${RAC2_MOVIES}")\n'
            f'FetchContent_Declare(lib URL "{lib.as_posix()}")\nFetchContent_MakeAvailable(lib)\n'
            "add_executable(game main.cpp)\nadd_custom_target(rac2-runtime-dlls)\n")
        (self.old / "main.cpp").write_text("int main() {}\n")

    def build(self, root, movies=True):
        self.use(root)
        exe = root / "build" / ("game.exe" if setup.WINDOWS else "game")
        self.patch(movies_available=lambda: movies, EXE=exe)
        with quiet():
            setup.build(1)
        return (root / "build/movies.txt").read_text()

    def test_movies_follow_ffmpeg(self):
        self.assertEqual(self.build(self.old, movies=False), "OFF")
        self.assertEqual(self.build(self.old, movies=True), "ON")
        self.assertEqual(self.build(self.old, movies=False), "OFF")

    def test_after_the_folder_was_moved(self):
        self.build(self.old)
        new = self.dir / "new"
        self.old.rename(new)
        (new / "build/gen").mkdir()
        (new / "build/gen/images.cpp").write_text("kept")
        self.build(new)
        self.assertEqual((new / "build/gen/images.cpp").read_text(), "kept")


if __name__ == "__main__":
    unittest.main(warnings="ignore")
