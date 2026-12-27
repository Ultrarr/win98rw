#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The files of CDSHARE.EXE (tests/cdshare.c), for scripts/cdshare.sh.

cdshare.py make DATA              the CD's DATA.BIN
cdshare.py check LOG DIR DATA     DIR (a copy of C:\\CDSHARE) against what LOG says was written, COPY.BIN
                                  against DATA: exit code 1 and the names if something is wrong"""
import os
import sys

HALF = [bytes((i * 7 + c) & 255 for i in range(512)) for c in range(256)]


def pat(seed, at, n):               # pat() in tests/cdshare.c, half a KiB at a time
    out = bytearray()
    for i in range(at & ~511, at + n, 512):
        out += HALF[((i >> 9) * 13 + (i >> 17) * 5 + seed * 31 + 1) & 255]
    return bytes(out[at & 511:(at & 511) + n])


def read(name):
    if not os.path.exists(name):
        return None
    with open(name, 'rb') as f:
        return f.read()


def check(log, where, data):
    text = read(log).decode('latin-1')
    want = {} if '\nCDSHARE play:' in text else {'COPY.BIN': read(data)}
    for line in text.splitlines():
        if line.startswith('CDSHARE file '):
            name, *nums = line.split()[2:]
            size, seed, seed2, at2, len2 = map(int, nums)
            want[name] = pat(seed, 0, at2) + pat(seed2, at2, len2) + pat(seed, at2 + len2, size - at2 - len2)
    bad = [name for name in want if read(f'{where}/{name}') != want[name]]
    print(f'    {len(want)} files looked at', *(f'\n    wrong: {name}' for name in bad))
    return bool(bad) or len(want) < 3


if sys.argv[1] == 'make':
    with open(sys.argv[2], 'wb') as f:
        f.write(pat(0, 0, 3333333))
else:
    sys.exit(check(*sys.argv[2:]))
