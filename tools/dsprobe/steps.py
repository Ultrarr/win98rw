#!/usr/bin/env python3
"""The level of DSPROBE's tones in the emulator's recording, for each step of
its log. The recording is matched by the 3000 Hz tone the probe starts with.

Usage: steps.py DSPROBE.LOG FILE.wav HZ[,HZ...]     left/right level per step
       steps.py DSPROBE.LOG FILE.wav HZ --timeline  the same every 50 ms
The level is in percent of the tone's own amplitude (a quarter of full
scale), from the middle of the step.
SPDX-License-Identifier: GPL-2.0-or-later"""
import re
import sys
import wave

import numpy as np


def levels(x, rate, hz):
    """the amplitude of hz, left and right, in percent of what DSPROBE plays"""
    t = np.exp(-2j * np.pi * hz * np.arange(len(x)) / rate) * np.hanning(len(x))
    return [round(4 * abs(np.dot(x[:, c], t)) / len(x) / 8192 * 100) for c in (0, 1)]


def main():
    log, path, tones = sys.argv[1:4]
    tones = [int(h) for h in tones.split(',')]
    with wave.open(path) as w:
        rate, ch = w.getframerate(), w.getnchannels()
        x = np.frombuffer(open(path, 'rb').read()[44:], dtype='<i2')
    x = x[:len(x) // ch * ch].reshape(-1, ch)
    if ch == 1:
        x = np.repeat(x, 2, axis=1)
    n = rate // 100
    for start in range(0, len(x) - 2 * n, n):
        # several in a row, so that Windows' own start sound does not count
        if all(min(levels(x[start + k * n:start + (k + 2) * n], rate, 3000)) > 60 for k in (0, 5, 10)):
            break
    else:
        raise SystemExit('no 3000 Hz tone in the recording')
    lines = open(log, encoding='latin1').read().replace('\r', '').split('\n')
    steps = [(int(m[1]), m[2]) for m in (re.match(r'@(\d+) (.*)', s) for s in lines) if m]
    if '--timeline' in sys.argv:
        for ms in range(0, steps[-1][0] + 1000, 50):
            a = start + ms * rate // 1000
            piece = x[a:a + rate // 20]
            if len(piece) < rate // 20:
                break
            names = '; '.join(s for t, s in steps if ms <= t < ms + 50)
            print(ms, *('%d:%d/%d' % (h, *levels(piece, rate, h)) for h in tones), names)
        return
    for ms, name in steps:
        a = start + (ms + 250) * rate // 1000
        piece = x[a:a + rate * 3 // 10]
        if len(piece) < rate // 10:     # nothing is recorded while the card is stopped
            break
        print(f'{ms:6} ', *('%d:%3d/%-3d' % (h, *levels(piece, rate, h)) for h in tones), '', name)


main()
