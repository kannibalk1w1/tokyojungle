#!/usr/bin/env python3
"""Cut the lifted PPU code into equal files, so the compiler can work on them side by side.

    split_ppu.py [--parts 10] [--dir generated]

The lifter writes one 37 MB file and one of 5 MB, and the big one alone decides how
long a build takes. Nothing but the file boundaries changes: same functions, same
order. Running it again gives the same files.
"""
import argparse
from pathlib import Path
import re
import sys

START = re.compile(r"^(?=void func_[0-9A-F]{8}\()", re.M)


def split(folder, parts):
    paths = sorted(folder.glob("ppu_recomp_[0-9][0-9][0-9].cpp"))
    if not paths:
        raise SystemExit("no generated PPU files in %s" % folder)
    head, functions = None, []
    for path in paths:
        first, *rest = START.split(path.read_text())
        if head is None:
            head = first
        if first != head or not rest:
            raise SystemExit("%s does not start like the first file; not split" % path.name)
        rest[-1] = rest[-1].rstrip("\n") + "\n\n"
        functions += rest
    total, done, files = sum(map(len, functions)), 0, [[] for _ in range(parts)]
    for function in functions:
        files[min(parts - 1, done * parts // total)].append(function)
        done += len(function)
    if not all(files):
        raise SystemExit("too few functions for %d files" % parts)
    for path in paths[parts:]:
        path.unlink()
    for i, body in enumerate(files):
        path, text = folder / ("ppu_recomp_%03d.cpp" % i), head + "".join(body)
        if not path.exists() or path.read_text() != text:
            path.write_text(text)
    return len(functions), [sum(map(len, body)) for body in files]


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--parts", type=int, default=10)
    parser.add_argument("--dir", type=Path, default=Path(__file__).resolve().parents[1] / "generated")
    args = parser.parse_args()
    count, sizes = split(args.dir, args.parts)
    print("%d functions in %d files, %.1f to %.1f MB" % (count, len(sizes), min(sizes) / 1e6, max(sizes) / 1e6))
    sys.exit(0)
