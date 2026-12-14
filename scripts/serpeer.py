#!/usr/bin/env python3
"""The far end of QEMU's COM1 for SERTEST (tests/sertest.c).

Usage: serpeer.py SOCKET OUT
Connects to the unix socket of QEMU's chardev (-chardev socket,server).
Everything the guest sends (the kernel log, SERTEST's and SERDOS's
lines) goes to the file OUT. After the line "SERTEST: echo" the next
ECHO_N bytes go back to the guest as they come. Ends when QEMU closes
the socket.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import socket
import sys
import time

ECHO_N = 32768
MARK = b'SERTEST: echo\r\n'


def main():
    path, out = sys.argv[1], sys.argv[2]
    s = None
    deadline = time.time() + 30
    while time.time() < deadline:
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.connect(path)
            break
        except OSError:
            s = None
            time.sleep(0.05)
    if not s:
        print('serpeer: no socket at', path, file=sys.stderr)
        return 1
    seen = b''
    echo = -1                       # bytes still to echo; -1: before the mark
    with open(out, 'wb') as f:
        while True:
            try:
                data = s.recv(4096)
            except OSError:
                return 0
            if not data:
                return 0
            f.write(data)
            f.flush()
            if echo < 0:
                seen = (seen + data)[-4096:]
                i = seen.find(MARK)
                if i < 0:
                    continue
                data = seen[i + len(MARK):]
                echo = ECHO_N
            if echo > 0 and data:
                part = data[:echo]
                s.sendall(part)
                echo -= len(part)


if __name__ == '__main__':
    sys.exit(main())
