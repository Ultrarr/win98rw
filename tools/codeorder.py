#!/usr/bin/env python3
"""Puts the functions of a DLL that the desktop uses together in its code
(docs/BENCH.md, "The desktop's code on fewer pages"): a page of code takes
memory, and a read of the disk, for one function on it that runs.

    ld --verbose | codeorder.py script ORDER > DLL.ld
        the linker's own script with the functions of ORDER first
    codeorder.py profile DLL.nm QPROF-OUT:LOW-HIGH ... > ORDER
        the functions that ran, from qprof runs (scripts/codeorder.sh): a
        group for each run and its phases, without those of the groups before

ORDER has a function a line, # starts a comment. The names are those of the
sections -ffunction-sections makes (.text$NAME). One that is not there any
more does no harm, a new one lies behind with the rest: the list only
decides about memory, never about what works.
SPDX-License-Identifier: GPL-2.0-or-later"""
import bisect
import os
import re
import sys

# What the sources keep together themselves (w32/lib/mini.h, k32.h, ttf.c,
# draw.c): in the order of their names, as the linker's own script has them.
# They come first: the start reads what lies next to its pages too, so the
# first program that ends does not wait for the disk for them.
OWN = ["fr_a", "fr_m", "fr_z", "fr_za", "fr_zm", "open", "open_a", "open_m", "open_z", "end_a", "end_m"]


def functions(path):
    with open(path) as f:
        return [n for n in (line.split("#")[0].strip() for line in f) if n]


def script(order):
    text = sys.stdin.read().split("=" * 50)
    if len(text) != 3:
        sys.exit("codeorder: this is not what ld --verbose prints")
    rest = "    *(SORT(.text$*))\n"
    if text[1].count(rest) != 1:
        sys.exit("codeorder: the linker's script has no line for .text$*")
    lines = ["    *(.text$%s)\n" % n for n in OWN]
    lines += ["    *(.text$%s .text$%s.*)\n" % (n, n) for n in functions(order)]
    print(text[1].replace(rest, "".join(lines) + rest))


def profile(nm, groups):
    syms = []
    with open(nm) as f:
        for p in map(str.split, f):
            if len(p) == 3 and p[1] in "tT" and p[2][0] == "_":
                syms.append((int(p[0], 16), p[2][1:].split("@")[0]))
    syms.sort()
    at = [a for a, _ in syms]
    done = set()
    for g in groups:
        out, _, phases = g.rpartition(":")
        lo, hi = map(int, phases.split("-"))
        names = set()
        with open(out) as f:
            for p in map(str.split, f):
                if p[0] == "T" or not lo <= int(p[0]) <= hi:
                    continue
                pc = int(p[1], 16)
                if at[0] <= pc < at[-1] + 4096:
                    name = syms[bisect.bisect_right(at, pc) - 1][1]
                    names.add(re.sub(r"\.(constprop|isra|part|cold|lto_priv).*", "", name))
        names -= done
        done |= names
        print("# %s, phases %s: %d functions" % (os.path.basename(out), phases, len(names)))
        print("\n".join(sorted(names)))


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "script":
        script(sys.argv[2])
    elif len(sys.argv) > 3 and sys.argv[1] == "profile":
        profile(sys.argv[2], sys.argv[3:])
    else:
        sys.exit(__doc__)
