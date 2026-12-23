#!/usr/bin/env python3
"""Compare the pixels of two CLRPROBE /S runs (CLR8.BIN, CLR16.BIN, CLRMEM.BIN):
    clrcmp.py WIN98.BIN WIN98RW.BIN [PREFIX]
For each call whose pixels differ: how many, and the first four as
colour.pixel:theirs/ours (or the number of the value, where the call does
not draw the 1536 colours)."""
import struct
import sys


def load(name):
    data, at, calls = open(name, 'rb').read(), 0, {}
    while at + 64 <= len(data):
        _, size, width = struct.unpack_from('<4sII', data, at)
        call = data[at + 12:at + 64].split(b'\0')[0].decode()
        body = data[at + 64:at + 64 + size]
        calls[call] = [int.from_bytes(body[i:i + width], 'little') for i in range(0, size, width)]
        at += 64 + size
    return calls


def colours():
    """clrprobe.c, colours()"""
    seed, out = 1, []
    for i in range(1536):
        seed = (seed * 1664525 + 1013904223) & 0xFFFFFFFF
        v, ramp = i & 255, i >> 8
        out.append([(v, v, v), (v, 0, 0), (0, v, 0), (0, 0, v)][ramp] if ramp < 4 else
                   (seed >> 8 & 255, seed >> 16 & 255, seed >> 24))
    return ['%02x%02x%02x' % c for c in out]


def main():
    names = colours()
    a, b = load(sys.argv[1]), load(sys.argv[2])
    prefix = sys.argv[3] if len(sys.argv) > 3 else ''
    equal = 0
    for call, x in a.items():
        if not call.startswith(prefix):
            continue
        y = b.get(call)
        if y is None:
            print('%-36s missing' % call)
            continue
        diff = [i for i in range(min(len(x), len(y))) if x[i] != y[i]]
        if not diff and len(x) == len(y):
            equal += 1
            continue
        per = len(x) // 1536 if len(x) in (1536, 6144) and 'table' not in call else 0
        print('%-36s %5d of %5d ' % (call, len(diff), len(x)),
              *('%s:%x/%x' % ('%s.%d' % (names[i // per], i % per) if per else i, x[i], y[i]) for i in diff[:4]))
    print('%d calls alike' % equal)


main()
