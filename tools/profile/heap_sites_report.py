#!/usr/bin/env python3
"""What heap_sites.cpp wrote, read: who holds the heap in one snapshot, and what grew since another.

    heap_sites_report.py FILE [--from SECONDS] [--to SECONDS] [--top N] [--depth N]

--from: the snapshot at or after it (the first by default), --to: the one at or before it (the last). The sites sorted by how much
they grew; a site is the innermost frames that are not the C++ library's, --depth of them. Run it on the machine that made the file,
with the same binaries: the names come from addr2line."""
import argparse
import collections
import subprocess
import sys


def read(path):
    snaps = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("snapshot "):
                _, at, held, malloc = line.split()
                snaps.append((int(at), float(held), float(malloc), []))
            elif snaps and line.endswith("\n"):
                head, *frames = line.rstrip("\n").split("\t")
                size, count = head.split()
                snaps[-1][3].append((float(size), int(count), tuple(frames)))
    return snaps


def names(frames):
    """frame -> [functions, innermost first] (the inlined ones too), with file:line where the binary has them"""
    by_module = collections.defaultdict(list)
    for f in frames:
        module, _, off = f.rpartition("+")
        by_module[module].append((f, int(off, 16)))
    out = {}
    for module, items in by_module.items():
        short = module.rsplit("/", 1)[-1]
        for f, off in items:
            out[f] = [f"{short}+{off:x}"]
        if module == "?":
            continue
        # (a return address: the call is the byte before it)
        ask = "".join(f"{max(off - 1, 0):#x}\n" for _, off in items)
        try:
            r = subprocess.run(["addr2line", "-a", "-f", "-C", "-i", "-e", module], input=ask, capture_output=True, text=True, check=False)
        except FileNotFoundError:
            sys.exit("addr2line is needed (binutils)")
        blocks = []
        for line in r.stdout.splitlines():
            if line.startswith("0x"):
                blocks.append([])
            elif blocks:
                blocks[-1].append(line)
        for (f, _), b in zip(items, blocks):
            got = [(f"std:: {b[i]}" if "/c++/" in b[i + 1] and not b[i].startswith("std::") else b[i],
                    b[i + 1].rsplit("/", 1)[-1].split(" ")[0]) for i in range(0, len(b) - 1, 2)]
            got = [n if at.startswith("?") else f"{n} ({at})" for n, at in got if n != "??"]
            if got:
                out[f] = got if short.endswith("native") or "(" in got[0] else [f"{g} [{short}]" for g in got]
    return out


LIBRARY = ("std::", "__gnu_cxx::", "operator new", "void std::", "void* std::", "decltype", "__libc", "bool std::", "auto std::")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file")
    ap.add_argument("--from", dest="first", type=int, default=0)
    ap.add_argument("--to", dest="last", type=int, default=1 << 40)
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("--depth", type=int, default=5)
    a = ap.parse_args()
    snaps = read(a.file)
    early = next((s for s in snaps if s[0] >= a.first), None)
    late = next((s for s in reversed(snaps) if s[0] <= a.last), None)
    if early is None or late is None or late[0] < early[0]:
        sys.exit("no such snapshots")
    if early is late:
        early = (late[0], 0.0, 0.0, [])
    name = names({f for s in (early, late) for _, _, fr in s[3] for f in fr})

    def sites(snap):
        out = collections.defaultdict(lambda: [0.0, 0])
        for size, count, frames in snap[3]:
            stack = [n for f in frames for n in name[f]]
            i = 0
            while i < len(stack) - 1 and (stack[i].startswith(LIBRARY) or "libstdc++" in stack[i]):
                i += 1
            e = out[tuple(stack[i:i + a.depth])]
            e[0] += size
            e[1] += count
        return out

    was, is_ = sites(early), sites(late)
    mb = 1024.0 * 1024.0
    print(f"{early[0]} s: {early[1] / mb:.1f} MB by the samples (malloc's own count {early[2] / mb:.1f}); "
          f"{late[0]} s: {late[1] / mb:.1f} MB ({late[2] / mb:.1f})")
    print("  grew MB   held MB   samples")
    rows = sorted(set(was) | set(is_), key=lambda k: was.get(k, (0, 0))[0] - is_.get(k, (0, 0))[0])
    for k in rows[:a.top]:
        w, i = was.get(k, (0.0, 0)), is_.get(k, (0.0, 0))
        print(f"{(i[0] - w[0]) / mb:9.1f} {i[0] / mb:9.1f} {i[1]:9d}  " + "\n                                <- ".join(k))
    rest = sum(is_.get(k, (0.0, 0))[0] - was.get(k, (0.0, 0))[0] for k in rows[a.top:])
    print(f"{rest / mb:9.1f}  the other {max(len(rows) - a.top, 0)} sites together")


if __name__ == "__main__":
    main()
