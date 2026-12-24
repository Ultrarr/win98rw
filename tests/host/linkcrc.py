# SPDX-License-Identifier: GPL-2.0-or-later
"""Expose the CRC commands of the serial link's two guest programs."""
from pathlib import Path
import sys


def pieces():
    for macro, name, cuts in [
        ("AGENT", "apps/w98agent/agent.c", [
            ("static u32 crc_tab[256];", "static void send_all("),
            ("static const char *str_at(", "/* ---"),
            ("static u8 fbuf[", "/* ---"),
        ]),
        ("SYNC", "tools/w98sync/w98sync.c", [
            ("static u32 crc_tab[256];", "/* ---"),
            ("static void fail(", "static void hello("),
            ("static void do_crc(", "static int last_seq"),
        ]),
    ]:
        source = Path(name).read_text(encoding="utf-8")
        yield f"#ifdef {macro}\n"
        for start, stop in cuts:
            begin = source.index(start)
            line = 1 + source.count("\n", 0, begin)
            yield f'#line {line} "{name}"\n'
            yield source[begin:source.index(stop, begin)]
        yield "#endif\n"


if __name__ == "__main__":
    Path(sys.argv[1]).write_text("".join(pieces()), encoding="utf-8")
