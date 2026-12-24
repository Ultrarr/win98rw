# SPDX-License-Identifier: GPL-2.0-or-later
"""What the checkers of the guests' logs share: the command line, reading a log, failures."""
import argparse
from contextlib import contextmanager
import json
from pathlib import Path

# The usual end of a win98rw boot, after the driver is unloaded.
RW_END = "dpmi: client exits with code 0\nALL TESTS DONE\n"
# One page of a private stack less the header and the two sentinels.
STACK_ROOM = 4096 - 192 - 2 * 64


def require(ok, why):
    if not ok:
        raise ValueError(why)


def arguments(doc, modes=("se", "rw"), reference=None):
    """MODE LOG [--reference SE.log]"""
    parser = argparse.ArgumentParser(description=doc)
    parser.add_argument("mode", choices=list(modes))
    parser.add_argument("log", type=Path)
    parser.add_argument("--reference", type=Path, metavar="SE.log", help=reference)
    return parser


def read_log(path):
    return path.read_bytes().decode("latin1")


def read_reference(args):
    require(not args.reference.samefile(args.log), "reference must be a different boot")
    return read_log(args.reference)


@contextmanager
def failures(tag):
    """Ends the program with one line when a log cannot be read or is wrong."""
    try:
        yield
    except (OSError, ValueError) as exc:
        raise SystemExit(f"{tag} FAIL {exc}") from exc


def report(result):
    print(json.dumps(result, sort_keys=True))
