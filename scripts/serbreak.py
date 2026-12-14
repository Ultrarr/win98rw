#!/usr/bin/env python3
"""Sends three breaks to QEMU's COM1 for SERTEST /B (scripts/test-qemu.sh).

Usage: serbreak.py SOCKET LOG
Connects to the unix socket of QEMU's chardev in telnet mode
(-chardev socket,telnet=on): a telnet BREAK (IAC BRK) is a break on the
serial line. Once LOG (the debug console) says "waiting for three
breaks", three of them go 0.4 s apart. Reads and drops what comes in
until QEMU closes the socket.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import socket
import sys
import time


def main():
    path, log = sys.argv[1], sys.argv[2]
    s = None
    for _ in range(600):
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.connect(path)
            break
        except OSError:
            s = None
            time.sleep(0.05)
    if not s:
        return 1
    s.settimeout(0.2)
    sent = False
    end = time.time() + 120
    while time.time() < end:
        try:
            if not s.recv(4096):
                return 0
        except socket.timeout:
            pass
        except OSError:
            return 0
        if not sent:
            try:
                with open(log, 'rb') as f:
                    if b'waiting for three breaks' in f.read():
                        for _ in range(3):
                            s.sendall(b'\xff\xf3')     # IAC BRK
                            time.sleep(0.4)
                        sent = True
            except OSError:
                pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
