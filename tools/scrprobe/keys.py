#!/usr/bin/env python3
"""Presses the keys SCRPROBE.EXE /K, /D or /A asks for in QEMU.

usage: keys.py MONITOR_SOCKET DEBUGCON_LOG

QEMU runs with -monitor unix:MONITOR_SOCKET,server,nowait and
-debugcon file:DEBUGCON_LOG. Ends at "SCRPROBE: done".
SPDX-License-Identifier: GPL-2.0-or-later"""
import re
import socket
import sys
import time

sock, log = sys.argv[1], sys.argv[2]
done = 0
end = time.time() + 300
while time.time() < end:
    try:
        text = open(log, 'rb').read().decode('latin-1')
    except FileNotFoundError:
        text = ''
    asked = re.findall(r'PRESS (\S+)\n', text)
    for k in asked[done:]:
        s = socket.socket(socket.AF_UNIX)
        s.connect(sock)
        s.recv(4096)
        s.sendall(('sendkey %s 150\n' % k).encode())
        time.sleep(0.2)
        s.close()
        done += 1
    if 'SCRPROBE: done' in text:
        break
    time.sleep(0.05)
else:
    sys.exit('no answer from SCRPROBE')
