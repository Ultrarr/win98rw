#!/usr/bin/env python3
"""Checks QEMU's recording of the sound card (-audiodev wav) for the tones
the sound tests play: each tone is a sine of its own frequency, and each
must be the dominant one for at least the given time. HZ+HZ:MS asks for
two tones mixed: each must hold a good share of the window's energy (the
DirectSound mixer test plays two buffers at once).

Usage: wavcheck.py FILE.wav HZ[+HZ]:MS [...]    (exit 1 if one is missing)
       wavcheck.py FILE.wav --timeline          (prints the dominant tone per 20 ms)
SPDX-License-Identifier: GPL-2.0-or-later"""
import math
import struct
import sys

WIN_MS = 20


def read_wav(path):
    with open(path, 'rb') as f:
        data = f.read()
    if data[:4] != b'RIFF' or data[8:12] != b'WAVE':
        raise SystemExit(f'{path}: not a WAVE file')
    pos, fmt, pcm = 12, None, b''
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack('<I', data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b'fmt ':
            fmt = struct.unpack('<HHIIHH', body[:16])
        elif cid == b'data':
            pcm = data[pos + 8:]        # QEMU may not fix the size on an abrupt exit
            break
        pos += 8 + size + (size & 1)
    if not fmt or fmt[0] != 1 or fmt[5] != 16:
        raise SystemExit(f'{path}: expected 16-bit PCM')
    ch, rate = fmt[1], fmt[2]
    n = len(pcm) // (2 * ch)
    s = struct.unpack(f'<{n * ch}h', pcm[:n * ch * 2])
    mono = [sum(s[i * ch:(i + 1) * ch]) / ch for i in range(n)]
    return rate, mono


def power(x, rate, hz):
    """Goertzel: the power of frequency hz in the window x"""
    k = 2 * math.cos(2 * math.pi * hz / rate)
    a = b = 0.0
    for v in x:
        a, b = v + k * a - b, a
    return a * a + b * b - k * a * b


def shares(rate, mono, freqs):
    """per 20 ms window: the share of its energy at each frequency (empty
    when the window is near silence)"""
    w = rate * WIN_MS // 1000
    out = []
    for i in range(0, len(mono) - w + 1, w):
        x = mono[i:i + w]
        e = sum(v * v for v in x) * w / 2 + 1e-9
        out.append({hz: power(x, rate, hz) / e for hz in freqs} if e > w * w * 1e4 else {})
    return out


def has(share, tones):
    """a tone of its own: most of the window's energy at that frequency;
    a mix: each tone a good part of it and together most of it"""
    if not share:
        return False
    if len(tones) == 1:
        return share[tones[0]] > 0.5 and max(share, key=share.get) == tones[0]
    return all(share[hz] > 0.25 for hz in tones) and sum(share[hz] for hz in tones) > 0.6


def timeline(rate, mono, freqs):
    out = []
    for share in shares(rate, mono, freqs):
        hz = max(share, key=share.get) if share else 0
        out.append(hz if has(share, [hz]) else 0)
    return out


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    rate, mono = read_wav(sys.argv[1])
    if sys.argv[2] == '--timeline':
        freqs = [250, 440, 500, 750, 880, 1000, 1200, 1500, 2000]
        t = timeline(rate, mono, freqs)
        for i, hz in enumerate(t):
            print(f'{i * WIN_MS:6d} ms  {hz or "-"}')
        return
    want = []
    for a in sys.argv[2:]:
        hz, ms = a.split(':')
        want.append(([int(v) for v in hz.split('+')], int(ms)))
    freqs = {hz for tones, _ in want for hz in tones} | {250, 2000, 3000}
    sh = shares(rate, mono, sorted(freqs))
    bad = 0
    for tones, ms in want:
        got = sum(has(s, tones) for s in sh) * WIN_MS
        ok = got >= ms
        bad |= not ok
        name = ' + '.join(str(hz) for hz in tones)
        print(f'wavcheck: {name} Hz for {got} ms (want {ms}) {"ok" if ok else "MISSING"}')
    print(f'wavcheck: {len(mono) * 1000 // rate} ms recorded, {"PASS" if not bad else "FAIL"}')
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
