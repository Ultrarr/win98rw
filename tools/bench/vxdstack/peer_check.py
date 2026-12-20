# SPDX-License-Identifier: GPL-2.0-or-later
"""Check a 20 MiB WAITVXD boot, including V15CTX's live x87/FS/TLS test in contexts mode."""
import argparse
from pathlib import Path
import re

from peer_guest import check_guest


def require(ok, reason):
    if not ok:
        raise SystemExit("V15 FAIL " + reason)


def symbol(mapping, name):
    matches = re.findall(r"(?m)^[ \t]*(0x[0-9a-fA-F]+)[ \t]+" + name + r"\b", mapping)
    require(len(matches) == 1, "missing or ambiguous " + name)
    return int(matches[0], 16)


def check_peer(text, top, end):
    # The driver writes R without a newline. The kernel inserts one complete
    # record before the guest reports who supplied the token.
    addr = r"([0-9a-fA-F]{8})"
    record = (rf"(?<=R)\nV15 owner=(\d+) peer=(\d+) back=(\d+) trap={addr} other={addr} "
              rf"stack={addr} saved={addr} restored={addr} entries=(\d+) signals=(\d+) "
              r"tokens=(\d+) depth=(\d+) peer_depth=(\d+) free=(\d+),(\d+) "
              r"phys=(\d+),(\d+)\n(?= source=peer )")
    row = re.search(record, text)
    require(row and len(re.findall(r"\bV15\b", text)) == 1, "missing, duplicate or misplaced trace")
    owner, peer, back = map(int, row.groups()[:3])
    trap, other, stack, saved, restored = [int(s, 16) for s in row.groups()[3:8]]
    entries, signals, tokens, depth, peer_depth, free0, free1, phys0, phys1 = map(int, row.groups()[8:])
    require(owner == back and owner != peer and max(owner, peer) < 1024, "thread identity")
    require(entries > 0 and signals == 1 and tokens == 0, "peer entry or semaphore accounting")
    require((free0, phys0) == (free1, phys1) and free0 <= phys0 <= 5120, "frame accounting")

    # 76 bytes of protected-mode trap frame plus 16 spare bytes below
    # the top. The peer TSS uses a second run with two 64-byte guards.
    size, edge, frame = 32768, 64, 76 + 16
    require(trap == top - frame, "owner trap")
    other_stack = other + frame + edge - size
    for base in (stack, other_stack):
        require(end <= base <= 0xc1400000 - size and base % 4096 == 0, "private stack base")
    require(abs(stack - other_stack) >= size, "overlapping private stacks")
    require(0 < depth < size - 2 * edge and frame <= peer_depth < size - 2 * edge,
            "changed depth outside usable stack")
    high = stack + size - edge
    # peer.asm saves PUSHAD, EFLAGS, the return address and two arguments.
    require(saved == restored and saved % 4 == 0 and high - depth <= saved <= high - 48,
            "owner ESP or saved frame")
    return text[:row.start()] + text[row.end():], row[0].strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["control", "peer", "contexts"])
    parser.add_argument("map", type=Path)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    mapping = args.map.read_text(encoding="latin1")
    text = args.log.read_bytes().decode("latin1").replace("\r\n", "\n")
    top = symbol(mapping, "boot_stack_top")
    end = symbol(mapping, "_kernel_end")
    require(0xc0008000 <= top <= end <= 0xc1400000 and top % 16 == 0, "invalid kernel layout")
    names = ("v14_peer_enter", "v14_peer_resume")
    peer = args.mode != "control"
    if peer:
        enter, resume = [symbol(mapping, name) for name in names]
        require(0xc0000000 <= enter < resume < end, "invalid peer code")
        text, trace = check_peer(text, top, end)
    else:
        require(all(name not in mapping for name in names) and not re.search(r"\bV15\b", text),
                "peer code or trace in control")
    if args.mode == "contexts":
        marker = "\nG10a contexts PASS\n"
        require(text.count("G10a contexts") == 1 and marker + "G10a done\n" in text,
                "missing, duplicate or misplaced x87/FS/TLS result")
        text = text.replace(marker, "\n")
    try:
        order = check_guest(text, peer)
    except ValueError as exc:
        raise SystemExit(f"V15 FAIL {exc}") from exc
    if peer:
        print(trace)
    print("V15", args.mode, order, "PASS")


if __name__ == "__main__":
    main()
