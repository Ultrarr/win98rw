#!/usr/bin/env python3
"""Sends three breaks to QEMU's COM1 for SERTEST /B (scripts/test-qemu.sh).

Usage: serbreak.py SOCKET LOG OUT
Connects to the unix socket of QEMU's chardev in telnet mode
(-chardev socket,telnet=on): a telnet BREAK (IAC BRK) is a break on the
serial line. Once LOG (the debug console) says "waiting for three
breaks", four go with other bytes next to them, as when the far end runs at
a lower speed: they must not count. Then three go alone, 0.4 s apart. What
comes in goes to OUT until QEMU closes the socket.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import socket
import sys
import time

from qemulib import connect


def main():
    path, log = sys.argv[1], sys.argv[2]
    s = connect(path, 30)
    if not s:
        return 1
    s.settimeout(0.2)
    out = open(sys.argv[3], 'wb')
    sent = False
    end = time.time() + 120
    while time.time() < end:
        try:
            data = s.recv(4096)
            if not data:
                return 0
            out.write(data)
            out.flush()
        except socket.timeout:
            pass
        except OSError:
            return 0
        if not sent:
            try:
                with open(log, 'rb') as f:
                    if b'waiting for three breaks' in f.read():
                        for _ in range(4):
                            s.sendall(b'\x0f\xff\xf3\x0f')
                            time.sleep(0.4)
                        for _ in range(3):
                            s.sendall(b'\xff\xf3')     # IAC BRK
                            time.sleep(0.4)
                        sent = True
            except OSError:
                pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
