#!/usr/bin/env python3
"""The far end of QEMU's USB serial adapter for USBTEST (tests/usbtest.c).

Usage: usbser-peer.py SOCKET OUT
Connects to the unix socket of QEMU's chardev (-chardev socket,server):
QEMU plugs the usb-serial device in when the peer connects. Everything
the guest sends (the kernel log, USBTEST's line) goes to the file OUT;
once the guest has sent something (its driver has set the adapter up,
which empties the adapter's buffer), "PING" goes the other way, for
USBTEST to read. Ends when QEMU closes the socket.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import socket
import sys
import time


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
        print('usbser-peer: no socket at', path, file=sys.stderr)
        return 1
    sent = False
    with open(out, 'wb') as f:
        s.settimeout(0.5)
        while True:
            try:
                data = s.recv(4096)
                if not data:
                    return 0
                f.write(data)
                f.flush()
            except socket.timeout:
                pass
            except OSError:
                return 0
            if not sent and f.tell() > 0:
                time.sleep(0.5)
                s.sendall(b'PING\n')
                sent = True


if __name__ == '__main__':
    sys.exit(main())
