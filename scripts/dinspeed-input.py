#!/usr/bin/env python3
"""Input for DINSPEED (dinspeed.sh): from its line "input" on, a key or a step
of the mouse to QEMU's monitor every few milliseconds until QEMU ends.

Usage: dinspeed-input.py LOG SOCKET
SPDX-License-Identifier: GPL-2.0-or-later
"""
import sys
import time

from qemulib import connect


def main():
    log, sock = sys.argv[1:]
    mon = connect(sock, 30)
    if not mon:
        return 1
    mon.setblocking(False)
    on, n = False, 0
    while True:
        try:
            if mon.recv(65536) == b'':
                return 0
        except BlockingIOError:
            pass
        except OSError:
            return 0
        if not on:
            time.sleep(0.1)
            with open(log, 'rb') as f:
                on = b'DINSPEED: input' in f.read()
            continue
        n += 1
        step = 1 if n % 2 else -1
        line = 'sendkey %s 15' % 'asdf'[n // 4 % 4] if n % 4 == 0 else 'mouse_move %d %d' % (step, step)
        try:
            mon.send(line.encode() + b'\n')
        except BlockingIOError:
            pass
        except OSError:
            return 0
        time.sleep(0.012)


if __name__ == '__main__':
    sys.exit(main())
