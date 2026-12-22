# SPDX-License-Identifier: GPL-2.0-or-later
"""Expose the private file-node routines without the DOS and VxD entry points."""
from pathlib import Path
import sys


def nodes():
    path = Path("kernel/kfs.c")
    source = path.read_text(encoding="utf-8")
    for start, stop in [
        ("#define MAX_NODES ", "static struct fnode *node_find("),
        ("static int node_hold(", "static u32 sync_all("),
        ("static u32 cshift(", "static int node_read("),
        ("static int node_grow(", "/* ------------------------------------------ the FAT code for an FSD"),
    ]:
        begin = source.index(start)
        end = source.index(stop, begin)
        line = 1 + source.count("\n", 0, begin)
        yield f'#line {line} "{path.as_posix()}"\n'
        yield source[begin:end]


if __name__ == "__main__":
    Path(sys.argv[1]).write_text("".join(nodes()), encoding="utf-8")
