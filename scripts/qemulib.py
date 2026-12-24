"""QEMU from outside, for the scripts here: its sockets and its pictures.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import socket
import struct
import time
import zlib


def connect(path, seconds=10):
    """A monitor's or a chardev's unix socket, as soon as QEMU has made it; or None."""
    end = time.time() + seconds
    while time.time() < end:
        s = socket.socket(socket.AF_UNIX)
        try:
            s.connect(path)
            return s
        except OSError:
            s.close()
            time.sleep(0.05)
    return None


def take_ppm(path):
    """Width, height and RGB bytes of a screendump; the file goes."""
    parts = open(path, 'rb').read().split(maxsplit=4)
    if len(parts) < 5 or parts[0] != b'P6' or parts[3] != b'255':
        raise ValueError('not a picture: ' + path)
    os.remove(path)
    return int(parts[1]), int(parts[2]), parts[4]


def write_png(w, h, pix, out):
    raw = b''.join(b'\0' + pix[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    with open(out, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))
