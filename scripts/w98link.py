#!/usr/bin/env python3
"""The other computer's end of the serial test link (docs/W98LINK.md), in
Python: for the tests (scripts/test-qemu.sh, group "serial") and for a
Linux machine at the cable. On Windows use tools/w98link (C#), which has
the same commands.

Usage: w98link.py PORT COMMAND [ARGS]
PORT: unix:PATH (QEMU's -chardev socket), tcp:HOST:PORT, or a serial
device (/dev/ttyUSB0; needs pyserial), optionally ",BAUD" (115200).
Commands:
  hello                      the agent's line
  run "CMD" [--wait S]       start a program; with --wait its exit code
  put LOCAL REMOTE           send a file (LZ4-packed chunks, CRC checked;
                             REMOTE changes only once the whole file is there)
  get REMOTE LOCAL           fetch a file (CRC checked; LOCAL changes only
                             once the whole file is here)
  crc REMOTE                 size and CRC-32 of a file
  ls PATTERN                 list a directory (C:\\*.*)
  del REMOTE / mkdir REMOTE
  shot OUT.bmp [--bpp 24]    a screenshot
  keys TEXT                  type (letters, digits, space, \\n)
  mouse DX DY [BUTTONS]
  log [--follow]             the kernel log; --follow goes on through restarts
  reboot [--hard] / quit
  watchdog SECONDS           the kernel restarts the machine when the agent
                             stops for that long (0: off)
  reset                      three breaks: the kernel restarts the machine
                             (a serial device, or tcp: to a telnet chardev)
  sync DIR [--wait S] [--all]  update the disk from DIR (its C:\\ tree)
                             through W98SYNC at the next start: only
                             files whose CRC differs (docs/W98LINK.md)
  test OUT                   the test of scripts/test-qemu.sh
Bytes between frames (the kernel log before the agent runs, a panic)
are printed to stderr as they come.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import random
import shutil
import socket
import struct
import sys
import tempfile
import time
import zlib

T = dict(HELLO=1, RUN=2, WAIT=3, READ=4, WRITE=5, DEL=6, MKDIR=7, LIST=8, CRC=9, REPLACE=10,
         SHOT=0x10, SHOTREAD=0x11, KEYS=0x12, MOUSE=0x13, LOG=0x14, REBOOT=0x15, QUIT=0x16, WATCHDOG=0x17)
CHUNK = 1024
PART = 'W98LINK.TMP'            # a file on its way, next to its place there


class AgentError(Exception):
    pass


class Differs(AgentError):
    pass


class Text:
    """text between frames to stderr, without the bytes of damaged frames:
    those seldom have 16 printable ones in a row"""
    def __init__(self):
        self.run = b''                  # printable, too few so far
        self.on = False                 # in a text

    def __call__(self, data):
        out = b''
        for c in data:
            if c not in b'\t\r\n' and not 32 <= c < 127:
                self.run, self.on = b'', False
                continue
            self.run += bytes([c])
            if self.on or len(self.run) >= 16:
                out += self.run
                self.run, self.on = b'', True
        sys.stderr.write(out.decode('ascii'))
        sys.stderr.flush()


class Link:
    def __init__(self, port, raw=None, sock=None):
        self.raw = raw or Text()
        self.seq = random.randrange(256)
        self.buf = b''
        self.baud = 115200
        self.proto = None               # the agent's, once it said HELLO
        self.tries = 8
        if sock:
            self.sock = sock
            self._read = lambda t: self._sock_read(t)
            self._write = sock.sendall
            return
        if ',' in port:
            port, b = port.rsplit(',', 1)
            self.baud = int(b)
        if port.startswith('unix:') or port.startswith('tcp:'):
            if port.startswith('unix:'):
                s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                addr = port[5:]
            else:
                h, p = port[4:].rsplit(':', 1)
                s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                addr = (h, int(p))
            for _ in range(600):
                try:
                    s.connect(addr)
                    break
                except OSError:
                    time.sleep(0.05)
            else:
                raise AgentError('cannot connect to ' + port)
            self.sock = s
            self._read = lambda t: self._sock_read(t)
            self._write = s.sendall
        else:
            import serial  # pyserial
            self.ser = serial.Serial(port, self.baud, timeout=0.05, write_timeout=2)
            self._read = lambda t: self.ser.read(max(1, self.ser.in_waiting))
            self._write = self._ser_write

    def _ser_write(self, data):
        """RTS/CTS only while the far end holds CTS up: with a cable that has
        no such wires, or a machine that is off, a write would wait forever"""
        import serial
        try:
            cts = self.ser.cts
        except OSError:
            cts = False                 # no modem lines (a pty)
        if self.ser.rtscts != cts:
            self.ser.rtscts = cts
        try:
            self.ser.write(data)
        except serial.SerialTimeoutException:
            self.ser.reset_output_buffer()      # lost: the request is repeated

    def _sock_read(self, t):
        self.sock.settimeout(t)
        try:
            d = self.sock.recv(4096)
        except socket.timeout:
            return b''
        if not d:
            raise AgentError('the link closed')
        return d

    def pump(self, t=0.05):
        """bytes in; what is not a frame goes to raw"""
        d = self._read(t)
        if d:
            self.buf += d

    def frame(self):
        """the next whole frame (type, seq, payload) or None; skips bytes
        that do not make one"""
        b = self.buf
        while True:
            i = b.find(b'\xa5\x5a')
            if i < 0:
                keep = 1 if b.endswith(b'\xa5') else 0
                if len(b) - keep:
                    self.raw(b[:len(b) - keep])
                self.buf = b[len(b) - keep:]
                return None
            if i:
                self.raw(b[:i])
                b = b[i:]
            if len(b) < 6:
                self.buf = b
                return None
            n = b[4] | b[5] << 8
            if n > 1100:
                self.raw(b[:1])
                b = b[1:]
                continue
            if len(b) < 10 + n:
                self.buf = b
                return None
            if zlib.crc32(b[2:6 + n]) != struct.unpack_from('<I', b, 6 + n)[0]:
                self.raw(b[:1])
                b = b[1:]
                continue
            self.buf = b[10 + n:]
            return b[2], b[3], b[6:6 + n]

    def call(self, typ, payload=b'', timeout=None, tries=0):
        self.seq = (self.seq + 1) & 255
        f = struct.pack('<BBH', typ, self.seq, len(payload)) + payload
        f = b'\xa5\x5a' + f + struct.pack('<I', zlib.crc32(f))
        wait = timeout or (1.0 + len(f) * 10 / self.baud * 2)
        for n in range(tries or self.tries):
            if n and self.buf:
                # the start of an answer whose rest was lost, or a false one
                self.raw(self.buf)
                self.buf = b''
            self._write(f)
            end = time.time() + wait
            while time.time() < end:
                self.pump()
                while True:
                    fr = self.frame()
                    if not fr:
                        break
                    t, s, p = fr
                    if s != self.seq:
                        continue            # an old answer
                    if t == 0xFF:
                        left = p[4:].split(b'\0')[0].decode('latin-1')
                        raise AgentError('agent error %d' % struct.unpack_from('<I', p)[0]
                                         + (': the old file is now ' + left if left else ''))
                    if t == typ | 0x80:
                        return p
        raise AgentError('no answer to request %x' % typ)

    # ---------------------------------------------------------------- commands
    def hello(self, timeout=None):
        p = self.call(T['HELLO'], timeout=timeout, tries=1 if timeout else 0)
        self.proto = struct.unpack_from('<I', p)[0]
        return p[12:].split(b'\0')[0].decode('latin-1')

    def run(self, cmd):
        return struct.unpack('<I', self.call(T['RUN'], struct.pack('<I', 0) + cmd.encode('latin-1') + b'\0'))[0]

    def wait(self, rid, limit):
        end = time.time() + limit
        while True:
            done, code = struct.unpack('<II', self.call(T['WAIT'], struct.pack('<I', rid)))
            if done:
                return code
            if time.time() > end:
                return None
            time.sleep(0.2)

    def put(self, data, remote):
        rp = remote.encode('latin-1') + b'\0'
        off, flags = 0, 1
        while True:
            room = 1100 - 10 - len(rp)     # the payload's limit
            raw = data[off:off + 4 * CHUNK]
            packed = lz4_pack(raw)
            if packed is not None and len(packed) + 4 <= room:
                body, fl, step = struct.pack('<I', len(raw)) + packed, flags | 2, len(raw)
            else:
                step = min(CHUNK, room, len(data) - off)
                body, fl = data[off:off + step], flags
            self.call(T['WRITE'], struct.pack('<IIH', off, fl, len(rp)) + rp + body)
            off += step
            flags = 0
            if off >= len(data):
                return

    def get(self, remote):
        """every byte of a file, or AgentError"""
        rp = remote.encode('latin-1') + b'\0'
        out = b''
        while True:
            p = self.call(T['READ'], struct.pack('<II', len(out), CHUNK) + rp)
            if len(p) < 4:
                raise AgentError('%s: a damaged answer' % remote)
            size = struct.unpack_from('<I', p)[0]
            out += p[4:]
            if len(out) == size:
                return out
            if len(p) == 4 or len(out) > size:
                raise AgentError('%s: %d bytes came, the file has %d' % (remote, len(out), size))

    def crc(self, remote):
        # a large file takes the other side a while: the request is repeated
        # every second and carried out once
        p = self.call(T['CRC'], remote.encode('latin-1') + b'\0', tries=120)
        if len(p) != 8:
            raise AgentError('%s: a damaged answer' % remote)
        return struct.unpack('<II', p)

    def check(self, data, remote, at=None):
        """Differs unless the file there (now at another path: at) has
        exactly these bytes"""
        size, crc = self.crc(at or remote)
        if (size, crc) != (len(data), zlib.crc32(data)):
            raise Differs('%s differs: %d bytes, CRC-32 %08x there, %d bytes, %08x here'
                          % (remote, size, crc, len(data), zlib.crc32(data)))

    def send(self, data, remote):
        """put, checked; the file there stays as it was until the new one is
        whole on the disk"""
        if self.proto is None:
            self.hello()
        if self.proto < 2:
            sys.stderr.write('w98link: the agent there is older and replaces files at once\n')
            self.put(data, remote)
            return self.check(data, remote)
        cut = max(remote.rfind(c) for c in '\\/:') + 1
        if remote[cut:].upper() == PART:
            raise AgentError('%s is the name of a file on its way' % PART)
        part = remote[:cut] + PART
        try:
            self.put(data, part)
            self.check(data, remote, part)
            self.call(T['REPLACE'], part.encode('latin-1') + b'\0' + remote.encode('latin-1') + b'\0', tries=120)
        except AgentError:
            try:                        # if the link is still there
                self.call(T['DEL'], part.encode('latin-1') + b'\0', tries=1)
            except (AgentError, OSError):
                pass
            raise

    def fetch(self, remote):
        """get, checked"""
        data = self.get(remote)
        self.check(data, remote)
        return data

    def ls(self, pat):
        out, i = [], 0
        while i != 0xFFFFFFFF:
            p = self.call(T['LIST'], struct.pack('<I', i) + pat.encode('latin-1') + b'\0')
            i = struct.unpack_from('<I', p)[0]
            o = 4
            while o < len(p):
                attr, size = struct.unpack_from('<II', p, o)
                e = p.index(b'\0', o + 8)
                out.append((attr, size, p[o + 8:e].decode('latin-1')))
                o = e + 1
        return out

    def shot(self, bpp=16):
        w, h, bpp, n = struct.unpack('<IIII', self.call(T['SHOT'], struct.pack('<I', bpp), tries=120))
        s = b''
        while len(s) < n:
            s += self.call(T['SHOTREAD'], struct.pack('<II', len(s), CHUNK))
        bits, o = b'', 0
        while o < len(s):
            raw, packed = struct.unpack_from('<II', s, o)
            blk = s[o + 8:o + 8 + packed]
            bits += blk if packed == raw else lz4_unpack(blk, raw)
            o += 8 + packed
        return w, h, bpp, bits

    def keys(self, codes):
        self.call(T['KEYS'], bytes(codes), tries=60)

    def mouse(self, dx, dy, buttons=0, wheel=0):
        self.call(T['MOUSE'], struct.pack('<iiIi', dx, dy, buttons, wheel))

    def log(self, pos=0):
        p = self.call(T['LOG'], struct.pack('<I', pos))
        return struct.unpack_from('<I', p)[0], p[4:]

    def follow(self, out):
        """the kernel log as it grows, through broken links and restarts"""
        pos, tail, lost = 0, b'', False
        while True:
            try:
                if lost:
                    # the same log goes on only if the text before pos is
                    # what came last; else the machine has restarted
                    _, text = self.log(pos - len(tail))
                    if not tail or not text.startswith(tail):
                        pos, tail = 0, b''
                    sys.stderr.write('w98link: the agent answers again\n')
                    lost = False
                pos, text = self.log(pos)
            except AgentError:
                if not lost:
                    sys.stderr.write('w98link: no answer from the agent, waiting for it\n')
                lost = True
                continue
            out(text)
            tail = (tail + text)[-64:]
            if not text:
                time.sleep(1)


def save(path, data):
    """data in place of the local file path, which stays as it was if the
    write fails"""
    path = os.path.realpath(path)       # a link stays a link
    if os.path.exists(path) and not os.path.isfile(path):
        with open(path, 'wb') as f:     # a device or a pipe: nothing to keep
            f.write(data)
        return
    fd, part = tempfile.mkstemp(prefix='.w98link-', dir=os.path.dirname(path))
    try:
        with open(fd, 'wb') as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        if os.path.exists(path):
            shutil.copymode(path, part)
        else:
            mask = os.umask(0)
            os.umask(mask)
            os.chmod(part, 0o666 & ~mask)
        os.replace(part, path)
    except BaseException:
        os.unlink(part)
        raise


# ------------------------------------------------------------------- LZ4 blocks
def lz4_unpack(s, out):
    d = bytearray()
    i = 0
    while True:
        t = s[i]
        i += 1
        lit = t >> 4
        if lit == 15:
            while True:
                b = s[i]
                i += 1
                lit += b
                if b != 255:
                    break
        d += s[i:i + lit]
        i += lit
        if i >= len(s):
            break
        off = s[i] | s[i + 1] << 8
        i += 2
        m = (t & 15) + 4
        if t & 15 == 15:
            while True:
                b = s[i]
                i += 1
                m += b
                if b != 255:
                    break
        for _ in range(m):
            d.append(d[-off])
    if len(d) != out:
        raise AgentError('damaged LZ4 block')
    return bytes(d)


def lz4_pack(s):
    """greedy LZ4 block (inputs up to 64 KiB); None if it does not pay"""
    n, out, tab, i, anchor = len(s), bytearray(), {}, 0, 0

    def length(v):
        while v >= 255:
            out.append(255)
            v -= 255
        out.append(v)

    def seq(lit, off, m):
        t = len(out)
        out.append(min(lit, 15) << 4)
        if lit >= 15:
            length(lit - 15)
        out.extend(s[anchor:anchor + lit])
        if m:
            out.extend(struct.pack('<H', off))
            out[t] |= min(m - 4, 15)
            if m - 4 >= 15:
                length(m - 4 - 15)

    while i + 12 <= n:
        k = s[i:i + 4]
        j = tab.get(k)
        tab[k] = i
        if j is None or i - j > 65535:
            i += 1
            continue
        m = 4
        while i + m < n - 5 and s[j + m] == s[i + m]:
            m += 1
        seq(i - anchor, i - j, m)
        i += m
        anchor = i
    seq(n - anchor, 0, 0)
    return bytes(out) if len(out) < n else None


SCAN = {c: v for c, v in zip('1234567890', range(2, 12))}
SCAN.update({c: v for c, v in zip('qwertyuiop', range(0x10, 0x1A))})
SCAN.update({c: v for c, v in zip('asdfghjkl', range(0x1E, 0x27))})
SCAN.update({c: v for c, v in zip('zxcvbnm', range(0x2C, 0x33))})
SCAN.update({' ': 0x39, '\n': 0x1C, '.': 0x34, ',': 0x33, '-': 0x0C, '\\': 0x2B, '/': 0x35, '\t': 0x0F})


def text_codes(text):
    codes = []
    for ch in text:
        c = SCAN.get(ch.lower())
        if c is None:
            raise AgentError('no key for %r' % ch)
        shift = ch.isupper()
        if shift:
            codes.append(0x2A)
        codes += [c, c | 0x80]
        if shift:
            codes.append(0xAA)
    return codes


def write_bmp(path, w, h, bpp, bits):
    hdr = struct.pack('<IiiHHIIiiII', 40, w, h, 1, bpp, 0, len(bits), 2835, 2835, 0, 0)
    with open(path, 'wb') as f:
        f.write(b'BM' + struct.pack('<IHHI', 14 + len(hdr) + len(bits), 0, 0, 14 + len(hdr)) + hdr + bits)


# ----------------------------------------------------------------- the sync
SYNC_TRIES = 40                 # the loader waits a minute for a broken link
SKIP = {'W98SYNC.LST', 'W98RW.LOG', 'W98RW.OLD', 'PAGEFILE.SWAP', 'WINDOWS\\SYSTEM.DAT', 'WINDOWS\\USER.DAT'}


def is83(name):
    base, _, ext = name.partition('.')
    ok = set('ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-~!#$%&\'(){}^@`')
    return 0 < len(base) <= 8 and len(ext) <= 3 and '.' not in ext and set(base + ext) <= ok


def tree(src, all_files=False):
    """{'C:\\REL': bytes} of a directory; names that DOS cannot write are
    skipped (with a note)"""
    files = {}
    for d, dirs, names in os.walk(src):
        rel = os.path.relpath(d, src)
        parts = [] if rel == '.' else rel.upper().split(os.sep)
        if any(not is83(x) for x in parts):
            continue
        for n in sorted(names):
            r = '\\'.join(parts + [n.upper()])
            if not is83(n.upper()):
                print('w98link: skipped (not an 8.3 name):', r)
                continue
            if not all_files and r in SKIP:
                continue
            files['C:\\' + r] = open(os.path.join(d, n), 'rb').read()
    return files


def sync(link, files, wait=600, say=print):
    """the loader's list, then what differs: sent, checked, QUIT"""
    end = time.time() + wait
    told = False
    while True:
        try:
            line = link.hello(timeout=0.25)
            if line.startswith('win98rw sync'):
                break
            if not told:
                say('w98link: the agent answers: restarting the machine for the loader')
                link.call(T['REBOOT'], struct.pack('<I', 0))
                told = True
        except AgentError:
            pass
        if time.time() > end:
            raise AgentError('the loader did not call (W98SYNC in FDCONFIG.SYS?)')
    say('w98link: ' + line)
    link.tries = SYNC_TRIES
    have = {}
    for ln in link.get('?LIST').decode('latin-1').splitlines():
        p = ln.split()
        if len(p) == 3:
            have[p[0]] = (int(p[1]), int(p[2], 16))
    sent = sent_bytes = 0
    dirs = set()
    for path in sorted(files):
        data = files[path]
        if have.get(path) == (len(data), zlib.crc32(data)):
            continue
        parts = path.split('\\')
        for i in range(2, len(parts)):
            d = '\\'.join(parts[:i])
            if d not in dirs:
                link.call(T['MKDIR'], d.encode('latin-1') + b'\0')
                dirs.add(d)
        try:
            link.send(data, path)
        except Differs:
            link.send(data, path)       # once more
        sent += 1
        sent_bytes += len(data)
        say('w98link: sent %s (%d bytes)' % (path, len(data)))
    link.call(T['QUIT'])
    say('w98link: sync done: %d of %d files sent, %d bytes' % (sent, len(files), sent_bytes))
    return sent


# --------------------------------------------------------------------- the test
def selftest(link, out):
    """scripts/test-qemu.sh: the agent must answer, move files both ways,
    run programs and give their exit codes, list, take a screenshot,
    type and move the mouse, give the kernel log, and quit"""
    def say(s):
        print('w98link: ' + s, flush=True)

    end = time.time() + 150
    while True:
        try:
            say('hello: ' + link.hello(timeout=1.0))
            break
        except AgentError:
            if time.time() > end:
                raise
    data = bytes(random.getrandbits(8) for _ in range(6000)) + b'win98rw ' * 3000
    t0 = time.time()
    link.send(data, 'C:\\LINK.DAT')
    size, crc = link.crc('C:\\LINK.DAT')
    assert (size, crc) == (len(data), zlib.crc32(data)), 'crc %d %x' % (size, crc)
    back = link.fetch('C:\\LINK.DAT')
    assert back == data, 'the file came back different'
    say('file of %d bytes there and back, CRC ok, %.1f s' % (len(data), time.time() - t0))
    link._write(b'\xa5\x5a\x05\x01\x4c\x04' + bytes(500))    # and a client stopped in a frame
    time.sleep(0.5)
    link.call(T['HELLO'], tries=2)
    link.put(b'cut off', 'C:\\' + PART)     # a transfer that breaks off
    assert link.fetch('C:\\LINK.DAT') == data, 'the old file changed'
    for new in b'', data[::-1]:
        link.send(new, 'C:\\LINK.DAT')
        assert link.fetch('C:\\LINK.DAT') == new, 'the file was not replaced'
    link.call(T['MKDIR'], b'C:\\LINKDIR\0')
    for busy in 'C:\\LINKDIR', 'C:\\W98AGENT.EXE':
        try:
            link.send(b'x', busy)
        except AgentError as e:
            say('onto %s: %s' % (busy, e))
        else:
            raise AssertionError('%s was replaced' % busy)
    names = [e[2].upper() for e in link.ls('C:\\*.*')]
    assert not [n for n in names if n == PART or n.endswith('.TMP')], names
    say('file replaced')
    assert 'LINK.DAT' in names and 'SERTEST.EXE' in names, names
    say('listing: %d entries' % len(names))
    link.call(T['DEL'], b'C:\\LINK.DAT\0')
    assert 'LINK.DAT' not in [e[2].upper() for e in link.ls('C:\\*.*')]
    code = link.wait(link.run('C:\\SERTEST.EXE'), 60)
    assert code == 0, 'SERTEST exit code %r' % code
    try:
        link.run('C:\\NOSUCH.EXE')
        raise AssertionError('a missing program started')
    except AgentError as e:
        say('missing program: %s' % e)
    rid = link.run('C:\\SERTEST.EXE /T /K')
    time.sleep(1.0)
    link.keys(text_codes('ko'))
    link.mouse(5, 20)
    code = link.wait(rid, 60)
    assert code == 0, 'SERTEST /K exit code %r' % code
    say('keys and mouse: SERTEST /K exit code 0')
    w, h, bpp, bits = link.shot()
    assert w >= 320 and h >= 200 and len(bits) == ((w * bpp // 8 + 3) & ~3) * h, (w, h, bpp, len(bits))
    write_bmp(out + '.bmp', w, h, bpp, bits)
    say('screenshot %dx%d, %d bits' % (w, h, bpp))
    pos, text = link.log(0)
    assert b'com: COM1 at 3f8' in text or pos > len(text), text[:200]
    say('kernel log: %d bytes at once, position %d' % (len(text), pos))
    link.call(T['QUIT'])
    say('PASS')


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    port, cmd, a = sys.argv[1], sys.argv[2], sys.argv[3:]
    rawf = None
    if cmd == 'test':
        rawf = open(a[0] + '-raw.txt', 'wb')
    link = Link(port, raw=(lambda b: (rawf.write(b), rawf.flush())) if rawf else None)
    try:
        if cmd == 'test':
            selftest(link, a[0])
        elif cmd == 'hello':
            print(link.hello())
        elif cmd == 'run':
            rid = link.run(a[0])
            if '--wait' in a:
                code = link.wait(rid, float(a[a.index('--wait') + 1]))
                print('exit code', code)
                return 0 if code == 0 else 1
        elif cmd == 'put':
            with open(a[0], 'rb') as f:
                data = f.read()
            link.send(data, a[1])
        elif cmd == 'get':
            save(a[1], link.fetch(a[0]))
        elif cmd == 'crc':
            print('%d bytes, CRC-32 %08x' % link.crc(a[0]))
        elif cmd == 'ls':
            for attr, size, name in link.ls(a[0]):
                print('%-14s %10s' % (name, '<DIR>' if attr & 16 else size))
        elif cmd in ('del', 'mkdir'):
            link.call(T[cmd.upper()], a[0].encode('latin-1') + b'\0')
        elif cmd == 'shot':
            w, h, bpp, bits = link.shot(24 if '--bpp' in a and a[a.index('--bpp') + 1] == '24' else 16)
            write_bmp(a[0], w, h, bpp, bits)
        elif cmd == 'keys':
            link.keys(text_codes(a[0].replace('\\n', '\n')))
        elif cmd == 'mouse':
            link.mouse(int(a[0]), int(a[1]), int(a[2]) if len(a) > 2 else 0)
        elif cmd == 'log':
            def out(text):
                sys.stdout.write(text.decode('latin-1'))
                sys.stdout.flush()
            if '--follow' in a:
                link.follow(out)
            pos, text = link.log()
            while text:
                out(text)
                pos, text = link.log(pos)
        elif cmd == 'reboot':
            link.call(T['REBOOT'], struct.pack('<I', 1 if '--hard' in a else 0))
        elif cmd == 'quit':
            link.call(T['QUIT'])
        elif cmd == 'sync':
            sync(link, tree(a[0], '--all' in a), float(a[a.index('--wait') + 1]) if '--wait' in a else 600)
        elif cmd == 'watchdog':
            link.call(T['WATCHDOG'], struct.pack('<I', int(a[0])))
        elif cmd == 'reset':
            time.sleep(0.3)             # a break counts only after a silence
            for _ in range(3):
                if hasattr(link, 'ser'):
                    link.ser.send_break(0.3)
                else:
                    link._write(b'\xff\xf3')    # telnet BREAK
                time.sleep(0.4)
        else:
            print(__doc__)
            return 2
    except (AgentError, AssertionError, OSError) as e:
        print('w98link: FAIL', e, flush=True)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
