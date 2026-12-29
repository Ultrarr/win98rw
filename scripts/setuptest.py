#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Installs win98rw from build/setup.iso on small disks in QEMU, for
scripts/test-qemu.sh (docs/SETUP.md, "Tests"). The medium must be built with
SETUP_ARGS=/T: SETUP.EXE then names its pages on the debug port (E9h), and
this script presses the keys that a user would.

    setuptest.py ISO LOGDIR [QEMU [CPU [RAM]]] [SCENARIO...]

Scenarios (all of them by default, SETUP_JOBS= at a time; B= the build folder):
  fat16   an empty FAT16 partition on a disk without a boot record, from CD
  fat32   FAT32 with files of its own, from a USB stick; other partitions
          stay as they are, byte for byte
  dos     a DOS disk: AUTOEXEC.BAT and COMMAND.COM go to W98RWOLD.000, a
          boot record that is not ours stays
  again   Setup a second time on the result of fat16: nothing to copy but
          what the system has changed
  refuse  Windows, NTFS, extended and unformatted partitions: no choice
  full    too little room: nothing is written
  ioerror a write fails during the copy: restore old files, remove new ones
  booterr, mbrerr  writes to one sector fail even during rollback
After an install the disk starts alone and has to reach the desktop.
Exit code 0 when every scenario passed."""
import concurrent.futures
import hashlib
import os
import re
import struct
import subprocess
import sys
import time

from qemulib import connect

HERE = os.path.dirname(os.path.abspath(__file__))
HEADS, SPT = 16, 63
MIB = 2048                      # sectors


def run(*a, **k):
    return subprocess.run(a, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **k).stdout


class Disk:
    """A disk with primary partitions: (type, MiB, format, active)."""

    def __init__(self, path, parts, code=b''):
        self.path, self.parts = path, []
        table, at = b'', SPT
        for kind, mib, fmt, active in parts:
            n = mib * MIB // (HEADS * SPT) * HEADS * SPT - (SPT if at == SPT else 0)
            table += struct.pack('<B3sB3sII', 0x80 if active else 0, b'\0\1\0', kind, b'\xfe\xff\xff', at, n)
            self.parts.append((at, n))
            at += n
        with open(path, 'wb') as f:
            f.write(code.ljust(446, b'\0')[:446] + table.ljust(64, b'\0') + b'\x55\xaa')
            f.truncate((at + HEADS * SPT) * 512)
        for (start, n), (_, _, fmt, _) in zip(self.parts, parts):
            if fmt:
                run('mkfs.fat', '-F', str(fmt), '-n', 'MYDISK', '-g', f'{HEADS}/{SPT}', '-h', str(start),
                    '--offset', str(start), path, str(n // 2))

    def fs(self, i):
        return f'{self.path}@@{self.parts[i][0] * 512}'

    def put(self, i, name, data):
        parts = name.split('/')
        for k in range(1, len(parts)):
            subprocess.run(['mmd', '-D', 's', '-i', self.fs(i), '::/' + '/'.join(parts[:k])], capture_output=True)
        run('mcopy', '-o', '-i', self.fs(i), '-', '::/' + name, input=data)

    def get(self, i, name):
        r = subprocess.run(['mtype', '-i', self.fs(i), '::/' + name], capture_output=True)
        return r.stdout if r.returncode == 0 else None

    def names(self, i):
        out = run('mdir', '-/', '-a', '-b', '-i', self.fs(i), '::/').decode()
        return sorted(out.split('\n'))

    def sectors(self, at, n):
        with open(self.path, 'rb') as f:
            f.seek(at * 512)
            return f.read(n * 512)

    def digest(self, i=None):
        with open(self.path, 'rb') as f:
            if i is None:
                return hashlib.sha256(f.read()).digest()
            f.seek(self.parts[i][0] * 512)
            return hashlib.sha256(f.read(self.parts[i][1] * 512)).digest()

    def check(self, i):
        part = self.path + '.fsck'
        with open(part, 'wb') as f:
            f.write(self.sectors(*self.parts[i]))
        r = subprocess.run(['fsck.fat', '-n', part], capture_output=True, text=True)
        os.unlink(part)
        assert r.returncode == 0, 'fsck.fat: ' + r.stdout


class Setup:
    """The setup medium in QEMU with a disk."""

    def __init__(self, t, disk, usb=False, extra=(), drive=None):
        self.t, self.log = t, f'{t.dir}/{t.name}.log'
        mon = f'{t.dir}/{t.name}.mon'
        for f in (self.log, mon):
            if os.path.exists(f):
                os.unlink(f)
        if usb:
            medium = ['-device', 'piix3-usb-uhci', '-drive', f'if=none,id=u,format=raw,snapshot=on,file={t.iso}',
                      '-device', 'usb-storage,drive=u,bootindex=0']
        else:
            medium = ['-drive', f'if=ide,index={os.environ.get("CDAT", 2)},media=cdrom,format=raw,readonly=on,file={t.iso}', '-boot', 'd']
        self.p = subprocess.Popen(
            [t.qemu, '-cpu', t.cpu, '-m', t.ram, '-display', 'none', '-no-reboot', '-nic', 'none', '-serial', 'none',
             '-monitor', f'unix:{mon},server,nowait', '-debugcon', f'file:{self.log}', '-drive',
             drive or f'if=ide,index=0,media=disk,format=raw,file={disk.path}', *medium, *extra],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.mon = connect(mon)
        self.seen = 0

    def command(self, c):
        self.mon.sendall(c.encode() + b'\n')
        time.sleep(0.15)

    def keys(self, *names):
        for n in names:
            self.command('sendkey ' + n)

    def text(self):
        """The 25 lines of the text screen."""
        f = f'{self.t.dir}/{self.t.name}.vram'
        self.command(f'pmemsave 0xb8000 4000 "{f}"')
        time.sleep(0.2)
        b = open(f, 'rb').read()[::2].decode('cp437')
        os.unlink(f)
        return '\n'.join(b[i:i + 80].rstrip() for i in range(0, 2000, 80))

    def wait(self, want, limit=60):
        """Until a new log line matches; a stop page that was not expected fails."""
        end = time.time() + limit
        while time.time() < end:
            try:
                log = open(self.log, 'rb').read().decode('latin-1')
            except OSError:
                log = ''
            m = re.compile(want).search(log, self.seen)
            if m:
                self.seen = m.end()
                time.sleep(0.2)
                return m
            bad = re.compile(r'SETUP: stop: .*').search(log, self.seen)
            assert not bad, f'{bad.group()} instead of "{want}"\n{self.text()}'
            assert self.p.poll() is None, f'QEMU ended, waiting for "{want}"'
            time.sleep(0.2)
        raise AssertionError(f'no "{want}" in {limit} s\n{self.text()}')

    def page(self, name, *keys):
        self.wait(f'SETUP: page {name}\n')
        shown = self.text()
        self.t.note(shown)
        self.keys(*keys)
        return shown

    def end(self):
        try:
            self.command('quit')
            self.p.wait(10)
        except (OSError, subprocess.TimeoutExpired):
            self.p.kill()
            self.p.wait()


YES = ('y', 'e', 's')


class Test:
    def __init__(self, name, iso, logs, qemu, cpu, ram):
        self.name, self.iso, self.qemu, self.cpu, self.ram = 'setup-' + name, iso, qemu, cpu, ram
        self.dir, self.screens, self.path = logs, [], f'{logs}/setup-{name}.img'
        self.kind = name

    def note(self, text):
        self.screens.append(text)

    def install(self, disk, usb=False, boot_keys=('ret',), stop=None, **k):
        s = Setup(self, disk, usb, **k)
        try:
            s.page('welcome', 'ret')
            s.page('partition', 'ret')
            files = s.page('files', 'ret')
            boot = s.page('boot', *boot_keys)
            s.page('confirm', *YES)
            if stop:
                stop(s)
                return files, boot
            s.wait('SETUP: installed', 150)
            s.page('done', 'ret')
            s.wait('SETUP: restart')
            s.p.wait(20)
        finally:
            s.end()
        return files, boot

    def desktop(self, disk):
        """The disk alone reaches the desktop, and the first start has made
        the folders with long names."""
        log, mon, png = (f'{self.dir}/{self.name}-boot.{x}' for x in ('log', 'mon', 'png'))
        for f in (log, mon):
            if os.path.exists(f):
                os.unlink(f)
        p = subprocess.Popen(
            [self.qemu, '-cpu', self.cpu, '-m', self.ram, '-display', 'none', '-no-reboot', '-nic', 'none',
             '-serial', 'none', '-monitor', f'unix:{mon},server,nowait', '-debugcon', f'file:{log}',
             '-drive', f'if=ide,index=0,media=disk,format=raw,file={disk.path}', '-boot', 'c'],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        r = subprocess.run([sys.executable, f'{HERE}/sysboot.py', log, mon, png, '120'], capture_output=True, text=True)
        try:
            p.wait(10)
        except subprocess.TimeoutExpired:
            p.kill()
        assert r.returncode == 0, 'the installed system: ' + r.stdout
        self.note(r.stdout)

    # ---- the scenarios

    def installed(self, disk, i, old='W98RWOLD.000'):
        names = [n.upper() for n in disk.names(i)]
        for n in ('KERNEL.SYS', 'WINDOWS/W98RW.SYS', 'WINDOWS/SYSTEM/DDRAW.DLL', 'WINDOWS/SETUP.EXE'):
            assert '::/' + n in names, n + ' is missing'
        assert '::/WINDOWS/START MENU/PROGRAMS/STARTUP/' in names, 'no Start Menu folder'
        assert '::/WINDOWS/SETUP.1ST' not in names, 'SETUP.1ST is still there'
        assert len(disk.get(i, old + '/BOOT.BIN')) == 512 and len(disk.get(i, old + '/MBR.BIN')) == 512
        disk.check(i)

    def fat16(self):
        d = Disk(self.path, [(6, 100, 16, False)])
        mbr = d.sectors(0, 1)
        files, boot = self.install(d)
        assert ' 0 files are there with other' in files and 'empty (the disk cannot start)' in boot, boot
        assert d.get(0, 'W98RWOLD.000/MBR.BIN') == mbr
        new = d.sectors(0, 1)
        assert new[446] == 0x80 and new[447:] == mbr[447:] and new[0x1B8:0x1BE] == mbr[0x1B8:0x1BE], 'partition table'
        self.desktop(d)
        self.installed(d, 0)
        return d

    def again(self):
        d = self.fat16()
        before = d.get(0, 'WINDOWS/SYSTEM.DAT')
        old_mbr = d.sectors(0, 1)
        first_mbr = d.get(0, 'W98RWOLD.000/MBR.BIN')
        d.put(0, 'WINDOWS/SETUP.1ST', b'old first start\r\n')
        d.put(0, 'WINDOWS/SHELL.INI', b'; mine\r\n')
        d.put(0, 'WINDOWS/NOTES.TXT', b'mine\r\n')
        files, boot = self.install(d)
        assert 'win98rw is on this partition already' in files and "now: win98rw's" in boot, files + boot
        assert d.get(0, 'W98RWOLD.001/WINDOWS/SHELL.INI') == b'; mine\r\n'
        assert d.get(0, 'WINDOWS/SHELL.INI') != b'; mine\r\n' and d.get(0, 'WINDOWS/NOTES.TXT') == b'mine\r\n'
        assert d.get(0, 'W98RWOLD.000/MBR.BIN') == first_mbr
        assert d.get(0, 'W98RWOLD.001/MBR.BIN') == old_mbr
        assert d.get(0, 'W98RWOLD.001/WINDOWS/SETUP.1ST') == b'old first start\r\n'
        kept = d.get(0, 'W98RWOLD.001/WINDOWS/SYSTEM.DAT')
        assert kept in (before, None), 'the old registry'
        self.desktop(d)
        self.installed(d, 0, 'W98RWOLD.001')

    def fat32(self):
        d = Disk(self.path, [(0x0C, 300, 32, True), (6, 40, 16, False), (0x83, 20, None, False)], b'\xfa\x33\xc0GRUB ')
        d.put(0, 'Мои файлы/Long name.txt', b'mine\r\n' * 1000)
        d.put(1, 'DATA.TXT', b'other\r\n')
        other = d.digest(1), d.digest(2)
        # the boot record is GRUB's: M replaces it here
        files, boot = self.install(d, usb=True, boot_keys=('m', 'ret'))
        assert 'the GRUB boot manager' in boot, boot
        assert (d.digest(1), d.digest(2)) == other, 'another partition changed'
        assert d.get(0, 'W98RWOLD.000/MBR.BIN')[:8] == b'\xfa\x33\xc0GRUB '
        self.desktop(d)
        assert d.get(0, 'Мои файлы/Long name.txt') == b'mine\r\n' * 1000
        self.installed(d, 0)

    def dos(self):
        code = open(f'{HERE}/../build/freedos/FAT16.BIN', 'rb').read()
        # a boot record of another make that starts the active partition: ours
        # with another message
        mbr = open(os.path.join(os.environ.get('B', f'{HERE}/../build'), 'MBR.BIN'), 'rb').read().replace(b'No boot sector', b'Not bootable!!')
        d = Disk(self.path, [(6, 30, 16, True), (6, 90, 16, False)], mbr)
        mine = {'AUTOEXEC.BAT': b'@ECHO my own\r\n', 'COMMAND.COM': b'MZ old', 'IO.SYS': b'x' * 5000, 'CONFIG.SYS': b'FILES=9\r\n',
                'GAMES/DOOM.WAD': bytes(range(256)) * 400}
        for n, v in mine.items():
            d.put(1, n, v)
        run('mattrib', '+r', '+h', '-i', d.fs(1), '::/COMMAND.COM')
        first = d.digest(0)
        s = Setup(self, d)
        try:
            s.page('welcome', 'ret')
            s.page('partition', 'down', 'ret')
            files = s.page('files', 'l')
            listed = s.page('replaced', 'esc')
            s.page('files', 'ret')
            boot = s.page('boot', 'ret')
            s.page('confirm', *YES)
            s.page('done', 'ret')
            s.wait('SETUP: restart')
            s.p.wait(20)
        finally:
            s.end()
        assert '\\AUTOEXEC.BAT' in listed and '\\COMMAND.COM' in listed and 'DOOM' not in listed, listed
        assert 'DOS on this partition will not start any more' in boot and 'will be partition 2' in boot, boot
        assert d.digest(0) == first, 'the other partition changed'
        new = d.sectors(0, 1)
        assert new[:446] == mbr[:446] and new[446] == 0 and new[462] == 0x80, 'boot record'
        for n, v in mine.items():
            where = 'W98RWOLD.000/' + n if n in ('AUTOEXEC.BAT', 'COMMAND.COM') else n
            assert d.get(1, where) == v, where
        self.desktop(d)
        self.installed(d, 1)
        assert code[0x3E:510] == d.sectors(d.parts[1][0], 1)[0x3E:510]

    def refuse(self):
        d = Disk(self.path, [(0x0B, 80, 32, True), (7, 20, None, False), (5, 20, None, False), (6, 20, None, False)])
        d.put(0, 'WINDOWS/WIN.COM', b'x')
        before = d.digest()
        s = Setup(self, d)
        try:
            s.page('welcome', 'ret')
            shown = s.page('partition', 'ret', 'f3')
            s.wait('SETUP: left')
        finally:
            s.end()
        for want in ('WINDOWS folder', 'another file system', 'extended', 'not formatted', 'No partition here can be used'):
            assert want in shown, want + '\n' + shown
        assert d.digest() == before, 'the disk changed'

    def full(self):
        d = Disk(self.path, [(6, 40, 16, True)])
        d.put(0, 'BIG.DAT', bytes(30 << 20))
        before = d.digest()
        s = Setup(self, d)
        try:
            s.page('welcome', 'ret')
            s.page('partition', 'ret')
            s.wait('SETUP: stop: Not enough room')
            self.note(s.text())
        finally:
            s.end()
        assert d.digest() == before, 'the disk changed'

    def ioerror(self):
        self.write_error('copy')

    def booterr(self):
        self.write_error('boot')

    def mbrerr(self):
        self.write_error('mbr')

    def write_error(self, where):
        d = Disk(self.path, [(6, 60, 16, True)])
        d.put(0, 'AUTOEXEC.BAT', b'@ECHO my own\r\n')
        d.put(0, 'WINDOWS/W98RW.SYS', b'old kernel')
        d.put(0, 'WINDOWS/W98RW.COM', b'old loader')
        boot = d.sectors(0, 1), d.sectors(d.parts[0][0], 1)
        rules = f'{self.dir}/{self.name}.rules'
        # Fail every write, including retries and the restore operation.
        at = {'copy': d.parts[0][0] + 12 * MIB, 'boot': d.parts[0][0], 'mbr': 0}[where]
        if where == 'mbr':
            d.put(0, 'WINDOWS/SETUP.1ST', b'previous marker')
        with open(rules, 'w') as f:
            f.write(f'[inject-error]\nevent = "none"\niotype = "write"\nerrno = "5"\nsector = "{at}"\nonce = "off"\n')

        def stop(s):
            s.wait(f"SETUP: rollback files=0 boot={int(where == 'boot')} mbr={int(where == 'mbr')}", 150)
            s.wait('SETUP: failed: .*cannot be written')
            s.wait('SETUP: stop: win98rw is not installed')
            screen = s.text()
            if where != 'copy':
                sector = 'partition boot sector' if where == 'boot' else 'master boot record'
                assert f'{sector} could not be restored' in screen and 'W98RWOLD.000' in screen, screen
            self.note(s.text())
        self.install(d, stop=stop, drive=f'if=ide,index=0,media=disk,werror=report,rerror=report,cache=writethrough,'
                     f'driver=raw,file.driver=blkdebug,file.config={rules},file.image.driver=file,file.image.filename={d.path}')
        assert boot == (d.sectors(0, 1), d.sectors(d.parts[0][0], 1)), 'a boot sector changed'
        files = [n for n in d.names(0) if not n.endswith('/') and n != '']
        expected = ['::/AUTOEXEC.BAT', '::/WINDOWS/W98RW.COM', '::/WINDOWS/W98RW.SYS']
        if where != 'copy':
            for name, data in zip(('MBR.BIN', 'BOOT.BIN'), boot):
                assert d.get(0, 'W98RWOLD.000/' + name) == data
                expected.append('::/W98RWOLD.000/' + name)
        if where == 'mbr':
            assert d.get(0, 'WINDOWS/SETUP.1ST') == b'previous marker'
            expected.append('::/WINDOWS/SETUP.1ST')
        assert files == sorted(expected), files
        assert d.get(0, 'WINDOWS/W98RW.SYS') == b'old kernel' and d.get(0, 'AUTOEXEC.BAT') == b'@ECHO my own\r\n'
        d.check(0)

    def go(self):
        t = time.time()
        try:
            getattr(self, self.kind)()
            ok, why = True, ''
            os.unlink(self.path)
        except Exception as e:
            ok, why = False, f'{type(e).__name__}: {e}'
        with open(f'{self.dir}/{self.name}.txt', 'w') as f:
            f.write(('\n' + '-' * 80 + '\n').join(self.screens) + '\n' + why + '\n')
        print(f"{'PASS' if ok else 'FAIL'} {self.name} ({time.time() - t:.0f} s)", flush=True)
        if why:
            print('    ' + why.replace('\n', '\n    '), flush=True)
        return ok


ALL = ('again', 'fat32', 'dos', 'refuse', 'full', 'ioerror', 'booterr', 'mbrerr')      # again starts with fat16


def main():
    a = sys.argv[1:]
    names = [x for x in a if hasattr(Test, x)]
    a = [x for x in a if x not in names]
    iso, logs = a[0], os.path.abspath(a[1])
    qemu, cpu, ram = (a[2:] + ['qemu-system-i386', 'pentium', '32'][len(a) - 2:])[:3]
    os.makedirs(logs, exist_ok=True)
    env = [Test(n, os.path.abspath(iso), logs, qemu, cpu, ram) for n in names or ALL]
    with concurrent.futures.ThreadPoolExecutor(int(os.environ.get('SETUP_JOBS', max(2, (os.cpu_count() or 2) - 1)))) as pool:
        ok = list(pool.map(Test.go, env))
    sys.exit(0 if all(ok) else 1)


main()
