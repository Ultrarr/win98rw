#!/usr/bin/env python3
# Compresses a file the way Microsoft's COMPRESS.EXE does ("SZDD", see
# docs/cleanroom/szdd.md), for the driver pack test (tests/drivers/pack):
# DRVINST must expand such files as it copies them.
#   mkszdd.py IN OUT
# Greedy LZSS over the 4096-byte window (spaces at the start, writes from
# 4096 - 16), references of 3 to 18 bytes.
import sys

def compress(data):
    win = bytearray(b' ' * 4096)
    pos = 4096 - 16
    out = bytearray()
    i = 0
    while i < len(data):
        flags_at = len(out)
        out.append(0)
        flags = 0
        for bit in range(8):
            if i >= len(data):
                break
            best_len, best_src = 0, 0
            # look back in what was written (the window as it is now)
            for back in range(1, min(4096 - 18, i) + 1):
                src = (pos - back) & 4095
                n = 0
                while n < 18 and i + n < len(data) and data[i + n] == win[(src + n) & 4095] if n < back else (n < 18 and i + n < len(data) and data[i + n] == data[i + n - back]):
                    n += 1
                if n > best_len:
                    best_len, best_src = n, src
                    if n == 18:
                        break
            if best_len >= 3:
                out += bytes([best_src & 0xFF, ((best_src >> 4) & 0xF0) | (best_len - 3)])
                for k in range(best_len):
                    win[pos] = data[i + k]
                    pos = (pos + 1) & 4095
                i += best_len
            else:
                flags |= 1 << bit
                out.append(data[i])
                win[pos] = data[i]
                pos = (pos + 1) & 4095
                i += 1
        out[flags_at] = flags
    return out

def main():
    src, dst = sys.argv[1], sys.argv[2]
    data = open(src, 'rb').read()
    last = src.rsplit('.', 1)[-1][-1:].upper().encode() or b'\0'
    head = b'SZDD\x88\xf0\x27\x33A' + last + len(data).to_bytes(4, 'little')
    open(dst, 'wb').write(head + compress(data))

main()
