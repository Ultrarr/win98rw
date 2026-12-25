# SPDX-License-Identifier: GPL-2.0-or-later
"""Expose the private file-node routines without the DOS and VxD entry points."""
from pathlib import Path
import sys


def nodes():
    for name, start, stop in [
        ("kfsint.h", "#define MAX_NODES ", "struct target {"),
        ("kfs.c", "struct fnode nodes[", "struct fnode *node_find("),
        ("kfsint.h", "static inline void node_dirty(", "/* after a program wrote n bytes"),
        ("kfs.c", "static void wrote(", "/* a file of volume i is open */"),
        ("kfs.c", "static u32 cshift(", "int node_read("),
        ("kfs.c", "static int node_grow(", "/* ------------------------------------------ the FAT code for an FSD"),
    ]:
        path = Path("kernel") / name
        source = path.read_text(encoding="utf-8")
        begin = source.index(start)
        end = source.index(stop, begin)
        line = 1 + source.count("\n", 0, begin)
        yield f'#line {line} "{path.as_posix()}"\n'
        yield source[begin:end]


if __name__ == "__main__":
    Path(sys.argv[1]).write_text("".join(nodes()), encoding="utf-8")
