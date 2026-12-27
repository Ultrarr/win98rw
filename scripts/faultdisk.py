#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""faultdisk.py IMAGE SOCKET [SEEK_MS KIB_PER_S [N]]: serve a disk image to QEMU over NBD and fail
requests as the guest asks for it (docs/testing/win32.md, "Disk faults").

The guest writes a sector that begins with "W98FAULT ", a sequence number
and a command:
    write N   the next N write requests fail, nothing of them is written
    flush N   the next N FLUSH CACHE commands fail
    read S    reads of the sector with the 8.3 directory name S fail
    silent read, silent write
              the next read or write takes SILENT s and then succeeds: longer
              than the kernel waits for a drive (ata.c, WAIT_MS)
    off       no more faults (this request always succeeds)
A command other than off counts from 200 ms after the write, so that the
marker's own flush is not hit. Every fault is printed.

With SEEK_MS and KIB_PER_S requests take as long as on an old drive: the
seek unless a request goes on where the last one ended, then the transfer.
With N the N-th read that is not where the last one ended is silent, as after
"silent read": for a CD, on which the guest cannot write its commands (QEMU
stops the guest while it reads the second and later blocks of a command). The image may be read only."""
import os
import socket
import struct
import sys
import time

IHAVEOPT, REPLY, REQ, RSP = 0x49484156454F5054, 0x3E889045565A9, 0x25609513, 0x67446698
SILENT = 20
FLAGS = 1 | 4                       # has flags, sends flush


class Faults:
    def __init__(self, fd):
        self.fd, self.seen, self.next, self.at = fd, 0, None, 0
        self.write = self.flush = 0
        self.bad = -1
        self.silent = ''

    def marker(self, data):
        for i in range(0, len(data), 512):
            if data[i:i + 9] == b'W98FAULT ':
                seq, _, cmd = data[i + 9:i + 80].split(b'\0')[0].decode('ascii').strip().partition(' ')
                if int(seq) > self.seen:
                    self.seen = int(seq)
                    print('fault: command', cmd, flush=True)
                    self.next, self.at = cmd, time.monotonic() + 0.2
                    if cmd == 'off':
                        self.arm()
                        return True
        return False

    def arm(self):
        if self.next is None or (self.next != 'off' and time.monotonic() < self.at):
            return
        word, _, arg = self.next.partition(' ')
        self.next = None
        if word == 'off':
            self.write = self.flush = 0
            self.bad = -1
            self.silent = ''
        elif word == 'silent':
            self.silent = arg
        elif word == 'read':
            image = os.pread(self.fd, os.fstat(self.fd).st_size, 0)
            at = image.find(arg.encode('ascii'))
            while at >= 0 and at % 32:
                at = image.find(arg.encode('ascii'), at + 1)
            if at < 0:
                sys.exit(f'fault: no directory entry {arg}')
            self.bad = at // 512
        else:
            setattr(self, word, int(arg))


    def hold(self, cmd):
        if self.silent and cmd == ('read', 'write').index(self.silent):
            print('fault: silent', self.silent, flush=True)
            self.silent = ''
            time.sleep(SILENT)


def get(s, n):
    b = b''
    while len(b) < n:
        part = s.recv(n - len(b))
        if not part:
            raise EOFError
        b += part
    return b


def negotiate(s, size):
    s.sendall(b'NBDMAGIC' + struct.pack('>QH', IHAVEOPT, 1))
    get(s, 4)
    while True:
        _, opt, n = struct.unpack('>QII', get(s, 16))
        get(s, n)
        if opt == 1:                # EXPORT_NAME
            s.sendall(struct.pack('>QH', size, FLAGS) + bytes(124))
            return
        if opt in (6, 7):           # INFO, GO
            s.sendall(struct.pack('>QIII', REPLY, opt, 3, 12) + struct.pack('>HQH', 0, size, FLAGS))
            s.sendall(struct.pack('>QIII', REPLY, opt, 1, 0))
            if opt == 7:
                return
        else:
            s.sendall(struct.pack('>QIII', REPLY, opt, 0x80000001, 0))


def main():
    fd = os.open(sys.argv[1], os.O_RDWR if os.access(sys.argv[1], os.W_OK) else os.O_RDONLY)
    silent_at = int(sys.argv[5]) if len(sys.argv) > 5 else 0
    listen = socket.socket(socket.AF_UNIX)
    listen.bind(sys.argv[2])
    listen.listen(1)
    s, _ = listen.accept()
    negotiate(s, os.fstat(fd).st_size)
    f = Faults(fd)
    seek, rate = (float(sys.argv[3]) / 1000, float(sys.argv[4]) * 1024) if len(sys.argv) > 4 else (0, 0)
    head = after = -1
    while True:
        _, _, cmd, handle, at, n = struct.unpack('>IHHQQI', get(s, 28))
        data, error = b'', 0
        f.arm()
        if cmd == 0 and silent_at and at != after:
            silent_at -= 1
            if not silent_at:
                f.silent = 'read'
        after = at + n
        f.hold(cmd)
        if rate and cmd < 2:
            time.sleep((0 if at == head else seek) + n / rate)
            head = at + n
        if cmd == 0:
            if at <= f.bad * 512 < at + n:
                error = 5
                print('fault: read of sector', f.bad, flush=True)
            else:
                data = os.pread(fd, n, at)
        elif cmd == 1:
            data, body = b'', get(s, n)
            if not f.marker(body) and f.write:
                f.write -= 1
                error = 5
                print('fault: write of', n // 512, 'sectors at', at // 512, flush=True)
            else:
                os.pwrite(fd, body, at)
        elif cmd == 3:
            if f.flush:
                f.flush -= 1
                error = 5
                print('fault: flush', flush=True)
        else:
            return
        s.sendall(struct.pack('>IIQ', RSP, error, handle) + (b'' if error else data))


try:
    main()
except (EOFError, ConnectionError):
    pass
