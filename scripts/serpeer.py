#!/usr/bin/env python3
"""The far end of QEMU's COM1 for SERTEST (tests/sertest.c).

Usage: serpeer.py SOCKET OUT [AGENT]
Connects to the unix socket of QEMU's chardev (-chardev socket,server).
Everything the guest sends (the kernel log, SERTEST's and SERDOS's
lines) goes to the file OUT. After the line "SERTEST: echo" the next
ECHO_N bytes go back to the guest as they come. Then, with an argument
AGENT, it drives the test agent W98AGENT (scripts/w98link.py "test",
files AGENT-raw.txt and AGENT.bmp) and records again until QEMU closes
the socket.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import socket
import sys
import time

sys.path.insert(0, __import__('os').path.dirname(__file__))
import w98link  # noqa: E402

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
                if echo == 0 and len(sys.argv) > 3:
                    rc = agent(s, f, sys.argv[3])
                    if rc:
                        return rc


def agent(s, f, base):
    """the agent's test; what is not a frame still goes to f"""
    def raw(b):
        f.write(b)
        f.flush()
    link = w98link.Link(None, raw=raw, sock=s)
    try:
        w98link.selftest(link, base)
    except (w98link.AgentError, AssertionError) as e:
        print('w98link: FAIL', e, flush=True)
        f.write(b'\nw98link: FAIL ' + str(e).encode() + b'\n')
        return 0                    # the log shows it; QEMU still has to end
    finally:
        s.settimeout(None)          # back to plain recording
    return 0


if __name__ == '__main__':
    sys.exit(main())
