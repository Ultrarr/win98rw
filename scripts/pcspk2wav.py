#!/usr/bin/env python3
"""Rebuilds what the PC speaker played by pulse width (kernel/pcspk.c) from
QEMU's trace of the PIT's ports (-trace memory_region_ops_write), as a
16-bit WAVE file for wavcheck.py. QEMU's pcspk plays only square waves
(mode 3), so its own recording has the tones but not the samples.

While channel 2 is in mode 0 (control word 90h on port 43h), each write to
port 42h is one carrier tick: the speaker is low for that many PIT counts
and high for the rest of the tick. The level of a tick is therefore
(mid - count); ticks are spaced evenly at the carrier rate, which is what
the speaker would have played had the interrupts come on time.

Usage: pcspk2wav.py TRACE OUT.wav [PIT_COUNTS_A_TICK]   (default 64)
SPDX-License-Identifier: GPL-2.0-or-later"""
import re
import struct
import sys

PIT_HZ = 1193182


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    div = int(sys.argv[3]) if len(sys.argv) > 3 else 64
    rate = PIT_HZ // div
    pat = re.compile(rb"addr 0x(4[23]) value 0x([0-9a-f]+) size 1 name 'pit'")
    pwm, levels = False, []
    with open(sys.argv[1], 'rb') as f:
        for line in f:
            if b"'pit'" not in line:
                continue
            m = pat.search(line)
            if not m:
                continue
            port, val = m.group(1), int(m.group(2), 16)
            if port == b'43':
                if val & 0xC0 == 0x80:          # channel 2's control word
                    pwm = val == 0x90           # low byte only, mode 0
            elif pwm:
                levels.append(max(-32767, min(32767, (div // 2 - val) * 32767 // (div // 2))))
    with open(sys.argv[2], 'wb') as f:
        data = struct.pack(f'<{len(levels)}h', *levels)
        f.write(b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVE')
        f.write(b'fmt ' + struct.pack('<IHHIIHH', 16, 1, 1, rate, rate * 2, 2, 16))
        f.write(b'data' + struct.pack('<I', len(data)) + data)
    print(f'pcspk2wav: {len(levels)} ticks, {len(levels) * 1000 // rate} ms at {rate} Hz')


if __name__ == '__main__':
    main()
