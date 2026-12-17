"""Reads Ratchet & Clank: Going Commando's disc: the ISO 9660 file system, the level WADs and the
WAD LZ streams. Analysis and setup helper; it writes only under the paths it is given.

Formats: docs/formats/disc.md. No game data is stored here.
"""
import hashlib
import os
import struct
import sys

SECTOR = 2048

# The supported disc: the ports are written against this build.
SUPPORTED = {
    # serial, VER of SYSTEM.CNF -> SHA-1 of the boot ELF
    ("SCUS_972.68", "1.01"): None,  # filled from the first verified disc (tools/disc/known.txt)
}


class Iso:
    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        self.files = {}
        pvd = self.sector(16)
        if pvd[1:6] != b"CD001":
            raise ValueError("not an ISO 9660 image")
        root = pvd[156:156 + 34]
        self._walk(root, "")

    def sector(self, lba, n=1):
        self.f.seek(lba * SECTOR)
        return self.f.read(n * SECTOR)

    def read(self, lba, size):
        self.f.seek(lba * SECTOR)
        return self.f.read(size)

    def _walk(self, rec, prefix):
        lba = struct.unpack_from("<I", rec, 2)[0]
        size = struct.unpack_from("<I", rec, 10)[0]
        data = self.read(lba, size)
        off = 0
        while off < len(data):
            n = data[off]
            if n == 0:
                off = (off // SECTOR + 1) * SECTOR
                continue
            r = data[off:off + n]
            flags = r[25]
            name_len = r[32]
            name = r[33:33 + name_len]
            off += n
            if name in (b"\x00", b"\x01"):
                continue
            name = name.decode("ascii").split(";")[0]
            if flags & 2:
                self._walk(r, prefix + name + "/")
            else:
                self.files[prefix + name] = (struct.unpack_from("<I", r, 2)[0], struct.unpack_from("<I", r, 10)[0])

    def file(self, name):
        lba, size = self.files[name]
        return self.read(lba, size)


def wad_decompress(b, off=0):
    """Insomniac's WAD LZ77 stream at b[off:] -> bytes (the algorithm of ReRAC's wad.rs, ISC, © 2026 ReRAC contributors: THIRD_PARTY_NOTICES.md)."""
    if b[off:off + 3] != b"WAD":
        raise ValueError("not a WAD stream")
    total = struct.unpack_from("<I", b, off + 3)[0]
    s = memoryview(b)[off + 16:off + total]
    end = len(s)
    p = 0
    out = bytearray()

    def lit(n):
        nonlocal p
        out.extend(s[p:p + n])
        p += n

    def copy(disp, n):
        src = len(out) - disp
        if disp <= 0 or src < 0:
            raise ValueError("WAD: match before the output's start")
        for i in range(n):
            out.append(out[src + i])

    while p < end:
        flag = s[p]; p += 1
        if flag < 0x10:
            n = (s[p] + 18) if flag == 0 else flag + 3
            if flag == 0:
                p += 1
            lit(n)
            continue
        if flag < 0x20:
            ml = flag & 7
            if ml == 0:
                ml = s[p] + 7; p += 1
            b0 = s[p]; b1 = s[p + 1]; p += 2
            a = (flag >> 3) & 1
            far = b1 * 0x40 + (b0 >> 2)
            if a == 0 and far == 0:
                if ml != 1:
                    p = (p + 0xfff) & ~0xfff
                    continue
                lit(b0 & 3)
                continue
            disp = 0x4000 * (a + 1) + far
            n = ml + 2
            little = b0
        elif flag < 0x40:
            ml = flag & 0x1f
            if ml == 0:
                ml = s[p] + 0x1f; p += 1
            n = ml + 2
            b1 = s[p]; b2 = s[p + 1]; p += 2
            disp = b2 * 0x40 + (b1 >> 2) + 1
            little = b1
        else:
            b1 = s[p]; p += 1
            n = (flag >> 5) + 1
            disp = b1 * 8 + ((flag >> 2) & 7) + 1
            little = flag
        copy(disp, n)
        lit(little & 3)
    return bytes(out)


def system_cnf(iso):
    cnf = iso.file("SYSTEM.CNF").decode("ascii", "replace")
    kv = {}
    for line in cnf.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            kv[k.strip()] = v.strip()
    return kv


# ---- The level WAD (GC): docs/formats/disc.md ----
LEVEL_HEADER = struct.Struct("<iIii" + "II" * 4 + "II" * 6)  # 0x60


def level_header(wad):
    v = LEVEL_HEADER.unpack_from(wad, 0)
    names = ["data", "sound_bank", "gameplay", "occlusion", "chunk0", "chunk1", "chunk2", "chunk_bank0", "chunk_bank1", "chunk_bank2"]
    h = {"header_size": v[0], "sector": v[1], "id": v[2], "reverb": v[3]}
    for i, n in enumerate(names):
        h[n] = (v[4 + 2 * i], v[5 + 2 * i])  # (sector offset in the file, sectors)
    return h


DATA_FIELDS = ["overlay", "core_index", "gs_ram", "hud_header", "hud_bank0", "hud_bank1", "hud_bank2", "hud_bank3", "hud_bank4", "core_data", "transition_textures"]


def data_header(data):
    h = {}
    for i, n in enumerate(DATA_FIELDS):
        h[n] = struct.unpack_from("<II", data, i * 8)
    return h


# ---- Executables: docs/formats/disc.md ----
SECTION_NAMES = {0: ".lit", 1: ".bss", 2: ".data", 3: "lvl.vtbl", 4: "lvl.camvtbl", 5: "lvl.sndvtbl", 6: ".text"}


def ratchet_exe(b):
    """A level overlay: {dest, size, type (1 bytes, 8 zeroes), entry} headers, each followed by `size`
    bytes (zeroes for type 8 too), up to the end. -> (entry, [(dest, type, bytes)])"""
    pos = 0
    secs = []
    entry = None
    while pos + 16 <= len(b):
        dest, size, typ, ent = struct.unpack_from("<4I", b, pos)
        if size == 0 or typ not in (1, 8):
            break
        entry = ent
        secs.append((dest, typ, b[pos + 16:pos + 16 + size]))
        pos += 16 + size
    return entry, secs


def elf_sections(elf):
    """The boot ELF's sections: [(name, addr, type, bytes or size)]"""
    shoff = struct.unpack_from("<I", elf, 0x20)[0]
    shnum, shstr = struct.unpack_from("<HH", elf, 0x30)
    hdrs = [struct.unpack_from("<10I", elf, shoff + i * 40) for i in range(shnum)]
    so = hdrs[shstr][4]
    out = []
    for h in hdrs:
        name = elf[so + h[0]:elf.index(b"\0", so + h[0])].decode()
        if h[3] == 0:
            continue
        data = b"" if h[1] == 8 else elf[h[4]:h[4] + h[5]]
        out.append((name, h[3], h[1], data if h[1] != 8 else h[5]))
    return out


RESIDENT = (".vutext", "core.text", "core.data", "core.rdata", "core.bss", "core.lit")


def write_elf(path, entry, sections):
    """A plain MIPS ELF of `sections` [(name, addr, bytes or bss size)], for Ghidra (work/ only)."""
    names = b"\0" + b"".join(n.encode() + b"\0" for n, _, _ in sections) + b".shstrtab\0"
    data = bytearray(0x1000)
    shdrs = [b"\0" * 40]
    phdrs = []
    no = 1
    for n, addr, body in sections:
        if isinstance(body, int):
            shdrs.append(struct.pack("<10I", no, 8, 3, addr, len(data), body, 0, 0, 16, 0))
            phdrs.append(struct.pack("<8I", 1, len(data), addr, addr, 0, body, 6, 16))
        else:
            off = len(data)
            data += body
            data += b"\0" * (-len(data) % 16)
            exec_ = n.endswith("text")
            shdrs.append(struct.pack("<10I", no, 1, 6 if exec_ else 3, addr, off, len(body), 0, 0, 16, 0))
            phdrs.append(struct.pack("<8I", 1, off, addr, addr, len(body), len(body), 5 if exec_ else 6, 16))
        no += len(n) + 1
    stroff = len(data)
    data += names
    data += b"\0" * (-len(data) % 4)
    shdrs.append(struct.pack("<10I", no, 3, 0, 0, stroff, len(names), 0, 0, 1, 0))
    shoff = len(data)
    for h in shdrs:
        data += h
    phoff = 0x34
    assert phoff + 32 * len(phdrs) <= 0x1000
    hdr = b"\x7fELF\x01\x01\x01" + b"\0" * 9
    hdr += struct.pack("<HHIIIIIHHHHHH", 2, 8, 1, entry, phoff, shoff, 0x20924001, 0x34, 32, len(phdrs), 40, len(shdrs), len(shdrs) - 1)
    data[0:len(hdr)] = hdr
    for i, ph in enumerate(phdrs):
        data[phoff + 32 * i:phoff + 32 * (i + 1)] = ph
    open(path, "wb").write(data)


def level_overlay(iso, i):
    name = "G/LEVEL%d.WAD" % i
    lba, size = iso.files[name]
    h = level_header(iso.read(lba, 0x800))
    dsec, dn = h["data"]
    data = iso.read(lba + dsec, dn * SECTOR)
    off, n = data_header(data)["overlay"]
    return h, data[off:off + n]


def menu_overlay(iso):
    """The front end a level quits to (the same program as the boot ELF's, linked again at other addresses): G/MISC.WAD's
    table, {sector, sectors} from +0, its fifth entry."""
    lba, _ = iso.files["G/MISC.WAD"]
    off, n = struct.unpack_from("<II", iso.read(lba, 0x800), 0x20)
    return iso.read(lba + off, n * SECTOR)


def main(argv):
    if len(argv) < 3:
        print("usage: rac2disc.py ISO identify|list|levels|extract-overlays OUT")
        return 2
    iso = Iso(argv[1])
    cmd = argv[2]
    if cmd == "identify":
        cnf = system_cnf(iso)
        boot = cnf["BOOT2"].split("\\")[-1].split(";")[0]
        elf = iso.file(boot)
        print("boot", boot, "ver", cnf.get("VER"), "vmode", cnf.get("VMODE"), "elf_sha1", hashlib.sha1(elf).hexdigest(), "size", len(elf))
    elif cmd == "list":
        for k, (lba, size) in sorted(iso.files.items(), key=lambda kv: kv[1][0]):
            print("%8d %10d %s" % (lba, size, k))
    elif cmd == "ghidra-elfs":
        out = argv[3]
        os.makedirs(out, exist_ok=True)
        cnf = system_cnf(iso)
        boot = cnf["BOOT2"].split("\\")[-1].split(";")[0]
        elf = iso.file(boot)
        secs = elf_sections(elf)
        entry = struct.unpack_from("<I", elf, 0x18)[0]
        allsec = [(n, a, d) for n, a, t, d in secs if not n.startswith(".DVP") and n not in (".reginfo", ".shstrtab")]
        write_elf(os.path.join(out, "front.elf"), entry, allsec)
        resident = [(n, a, d) for n, a, t, d in secs if n in RESIDENT]
        for i in range(64):
            if "G/LEVEL%d.WAD" % i not in iso.files:
                continue
            h, ov = level_overlay(iso, i)
            e, osecs = ratchet_exe(ov)
            lsecs = [(SECTION_NAMES.get(k, ".s%d" % k), d, (len(b) if t == 8 else b)) for k, (d, t, b) in enumerate(osecs)]
            write_elf(os.path.join(out, "level%02d.elf" % i), e, resident + lsecs)
            print("level%02d.elf entry %x %s" % (i, e, " ".join("%s@%x+%x" % (n, a, b if isinstance(b, int) else len(b)) for n, a, b in lsecs)))
    elif cmd in ("levels", "extract-overlays"):
        out = argv[3] if len(argv) > 3 else None
        for i in range(64):
            name = "G/LEVEL%d.WAD" % i
            if name not in iso.files:
                continue
            lba, size = iso.files[name]
            head = iso.read(lba, 0x800)
            h = level_header(head)
            dsec, dn = h["data"]
            data = iso.read(lba + dsec, dn * SECTOR)
            dh = data_header(data)
            ov_off, ov_size = dh["overlay"]
            ov = data[ov_off:ov_off + ov_size]
            kind = "WAD" if ov[:3] == b"WAD" else "raw"
            print("level %2d id %2d data@%x+%x overlay +%x size %x (%s) %s" % (i, h["id"], dsec, dn, ov_off, ov_size, kind,
                  " ".join("%s=%x+%x" % (k, a, b) for k, (a, b) in dh.items() if k != "overlay" and b)))
            if out:
                os.makedirs(out, exist_ok=True)
                if kind == "WAD":
                    ov = wad_decompress(ov)
                open(os.path.join(out, "level%d.ovl" % i), "wb").write(ov)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
