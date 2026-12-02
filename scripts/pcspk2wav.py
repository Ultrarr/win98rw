#!/usr/bin/env python3
"""Rebuilds what the PC speaker played by pulse width (kernel/pcspk.c) from
the kernel log's "pcspk tap:" lines (W98RW_PCSPKTAP, vendor API 40Bh), as
a 16-bit WAVE file for wavcheck.py. QEMU's pcspk plays only square waves
(mode 3), so its own recording has the tones but not the samples.

Each count is one carrier tick: the speaker is low for that many PIT
counts and high for the rest of the tick, so the tick's level is
(mid - count). A tap starts with "pcspk tap: N counts of DIV" (DIV: PIT
counts a tick), then the counts in hex; taps follow each other in the
file.

Usage: pcspk2wav.py LOG OUT.wav
SPDX-License-Identifier: GPL-2.0-or-later"""
import re
import struct
import sys

PIT_HZ = 1193182


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    head = re.compile(rb'pcspk tap: (\d+) counts of (\d+)')
    data = re.compile(rb'pcspk tap: ([0-9a-f]+)\s*$')
    div, levels, taps = 64, [], 0
    with open(sys.argv[1], 'rb') as f:
        for line in f:
            m = head.search(line)
            if m:
                if int(m.group(1)):
                    div = int(m.group(2))
                    taps += 1
                continue
            m = data.search(line)
            if m:
                h = m.group(1)
                for i in range(0, len(h) - 1, 2):
                    c = int(h[i:i + 2], 16)
                    levels.append(max(-32767, min(32767, (div // 2 - c) * 32767 // (div // 2))))
    rate = PIT_HZ // div
    with open(sys.argv[2], 'wb') as f:
        pcm = struct.pack(f'<{len(levels)}h', *levels)
        f.write(b'RIFF' + struct.pack('<I', 36 + len(pcm)) + b'WAVE')
        f.write(b'fmt ' + struct.pack('<IHHIIHH', 16, 1, 1, rate, rate * 2, 2, 16))
        f.write(b'data' + struct.pack('<I', len(pcm)) + pcm)
    print(f'pcspk2wav: {taps} taps, {len(levels)} ticks, {len(levels) * 1000 // rate} ms at {rate} Hz')
    sys.exit(0 if levels else 1)


if __name__ == '__main__':
    main()
