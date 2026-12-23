"""The code images the recompiler translates, read from the user's disc.

* `core`: the boot ELF's resident code (`core.text`) with its data (`core.*`), always in memory.
* `front`: the boot ELF's own overlay (the front end), loaded at boot.
* `front2`: the front end again, linked at other addresses: loaded from G/MISC.WAD when a level quits to the menu.
* `levelNN`: each level WAD's code overlay, loaded over the front end's place.

An overlay image is analysed together with `core` (its code calls the resident code and the data
scans see both), and only its own code is translated.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "disc"))
import rac2disc  # noqa: E402
import fixes  # noqa: E402

CORE_DATA = ("core.text", "core.data", "core.rdata", "core.lit")
FRONT = (".lit", ".data", "lvl.vtbl", "lvl.camvtbl", "lvl.sndvtbl", ".text", "legal.data", "mc1.data")
OVERLAY_TEXT_SECTION = 6  # the ratchet executable's seventh section is .text


class Segment:
    def __init__(self, name, addr, data, code):
        self.name, self.addr, self.data, self.code = name, addr, data, code

    @property
    def end(self):
        return self.addr + len(self.data)


class Image:
    """name, entry, segments (own), base (the core segments for an overlay)."""

    def __init__(self, name, entry, segments, base=()):
        self.name, self.entry, self.segments, self.base = name, entry, list(segments), list(base)

    def all_segments(self):
        return self.base + self.segments

    def code_segments(self):
        return [s for s in self.segments if s.code]

    def is_own_code(self, a):
        return any(s.addr <= a < s.end for s in self.code_segments())

    def is_any_code(self, a):
        return any(s.code and s.addr <= a < s.end for s in self.all_segments())

    def word(self, a):
        for s in self.all_segments():
            if s.addr <= a and a + 4 <= s.end:
                return struct.unpack_from("<I", s.data, a - s.addr)[0]
        return None

    def text_range(self):
        c = self.code_segments()
        return min(s.addr for s in c), max(s.end for s in c)


def _boot_sections(iso):
    boot = rac2disc.system_cnf(iso)["BOOT2"]  # cdrom0:\SCUS_972.68;1
    elf = iso.file(boot.split("\\")[-1].split(";")[0])
    return {(n, a): (t, x) for n, a, t, x in rac2disc.elf_sections(elf)}, struct.unpack_from("<I", elf, 0x18)[0]


def load(iso_path, names):
    iso = rac2disc.Iso(iso_path)
    secs, entry = _boot_sections(iso)
    core = []
    for (n, a), (t, x) in secs.items():
        if n in CORE_DATA and t != 8:
            core.append(Segment(n, a, x, n == "core.text"))
    core.sort(key=lambda s: s.addr)
    out = []
    for name in names:
        if name == "core":
            out.append(Image("core", entry, core))
        elif name == "front":
            segs = [Segment(n, a, x, n == ".text") for (n, a), (t, x) in secs.items() if n in FRONT and t != 8]
            segs.sort(key=lambda s: s.addr)
            out.append(Image("front", 0x26EDE8, segs, core))
            fixes.apply(out[-1])
        elif name == "front2":
            ent, osecs = rac2disc.ratchet_exe(rac2disc.menu_overlay(iso))
            segs = [Segment(rac2disc.SECTION_NAMES.get(k, str(k)), dest, data, k == OVERLAY_TEXT_SECTION)
                    for k, (dest, typ, data) in enumerate(osecs) if typ != 8]
            out.append(Image("front2", ent, segs, core))
            fixes.apply(out[-1])
        elif name.startswith("level"):
            i = int(name[5:])
            _, ovl = rac2disc.level_overlay(iso, i)
            ent, osecs = rac2disc.ratchet_exe(ovl)
            segs = [Segment(rac2disc.SECTION_NAMES.get(k, str(k)), dest, data, k == OVERLAY_TEXT_SECTION)
                    for k, (dest, typ, data) in enumerate(osecs) if typ != 8]
            out.append(Image("level%02d" % i, ent, segs, core))
            fixes.apply(out[-1])
        else:
            raise SystemExit("unknown image " + name)
    return out


def all_names():
    return ["core", "front"] + ["level%02d" % i for i in range(27)] + ["front2"]
