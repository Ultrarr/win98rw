#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# mkpages.py OUT PAGES: the pages of CDPAGE.EXE. Each one begins with a
# function that returns its number (mov eax, n; ret), then dwords
# n << 12 | offset.
import struct
import sys

with open(sys.argv[1], 'wb') as f:
    for n in range(int(sys.argv[2])):
        f.write(struct.pack('<BIBH', 0xB8, n, 0xC3, 0))
        f.write(struct.pack('<1022I', *(n << 12 | o for o in range(8, 4096, 4))))
