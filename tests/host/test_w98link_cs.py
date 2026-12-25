"""Check what the C# w98link.exe writes on its computer against an agent in memory (docs/W98LINK.md).

Needs Windows with .NET Framework 4, or Mono (mcs and mono); skipped
without them. W98LINK_FULL names a folder on a nearly full disk, with less
than 3 MB free, for a real "disk full"; elsewhere Linux's file size limit
stands in for it.
"""

import os
from pathlib import Path
import shutil
import socket
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zlib

from test_w98link import OLD, PART, REMOTE, T, Agent, refuse_replace

SOURCE = Path(__file__).resolve().parents[2] / "tools/w98link/w98link.cs"
WINDOWS = sys.platform == "win32"
CSC = Path(os.environ.get("WINDIR", "")) / "Microsoft.NET/Framework/v4.0.30319/csc.exe"
BIG = bytes(3 << 20)


@unittest.skipUnless(CSC.is_file() if WINDOWS else shutil.which("mcs") and shutil.which("mono"),
                     "no C# compiler (.NET Framework 4 or Mono)")
class LocalFileTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        exe = Path(folder.name) / "w98link.exe"
        build = [CSC, "/nologo", "/r:System.Drawing.dll"] if WINDOWS else \
            ["mcs", "-langversion:5", "-r:System.Drawing"]
        subprocess.run([*build, f"-out:{exe}", SOURCE], check=True)
        cls.run_exe = [exe] if WINDOWS else ["mono", exe]

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.use(Path(folder.name))

    def use(self, folder):
        self.dir, self.local = folder, folder / "a.bin"

    def get(self, data, local=None, hook=None, **options):
        """w98link.exe get: its exit code"""
        return self.command(["get", REMOTE, local or self.local], {} if data is None else {REMOTE: data},
                            hook, **options)

    def command(self, args, files, hook, **options):
        with socket.create_server(("127.0.0.1", 0)) as server:
            server.settimeout(30)
            port = server.getsockname()[1]
            with subprocess.Popen([*self.run_exe, f"tcp:127.0.0.1:{port}", *args],
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **options) as p:
                try:
                    sock = server.accept()[0]
                    with sock:
                        Agent(sock, files, hook).start()
                        self.out = p.communicate(timeout=30)[0].decode(errors="replace")
                finally:
                    p.kill()
        return p.returncode

    def refused(self, data=b"new", code=3, **options):
        """get fails, and the local file and its folder stay as they were"""
        for old in OLD, None:
            with self.subTest(old=old):
                self.local.unlink(missing_ok=True)
                if old is not None:
                    self.local.write_bytes(old)
                self.assertEqual(self.get(data, **options), code, self.out)
                self.assertEqual([p.read_bytes() for p in self.dir.iterdir()], [] if old is None else [old], self.out)

    def test_get(self):
        for data in b"", b"x", os.urandom(5000):
            for old in None, OLD, bytes(9000):
                with self.subTest(size=len(data), old=old and len(old)):
                    self.local.unlink(missing_ok=True)
                    if old is not None:
                        self.local.write_bytes(old)
                    self.assertEqual(self.get(data), 0, self.out)
                    self.assertEqual(self.local.read_bytes(), data)
                    self.assertEqual(list(self.dir.iterdir()), [self.local])

    def test_get_damaged_answer(self):
        with mock.patch.object(Agent, "damage", 1):
            self.assertEqual(self.get(b"new"), 0, self.out)
        self.assertEqual(self.local.read_bytes(), b"new")

    def test_put(self):
        for data in b"", b"x", os.urandom(5000):
            for files in {}, {REMOTE: OLD}, {REMOTE: OLD, PART: b"cut off"}:
                with self.subTest(size=len(data), files=files):
                    self.local.write_bytes(data)
                    self.assertEqual(self.command(["put", self.local, REMOTE], files, None), 0, self.out)
                    self.assertEqual(files, {REMOTE: data})

    def test_put_fails(self):
        def bad_crc(typ, answer):
            return bytes(8) if typ == T["CRC"] else answer
        self.local.write_bytes(os.urandom(5000))
        for name, hook, patch in ("CRC", bad_crc, {"room": 1 << 30}), ("full disk", None, {"room": 4500}), \
                ("REPLACE", None, {"answer": refuse_replace}):
            with self.subTest(name), mock.patch.multiple(Agent, **patch):
                files = {REMOTE: OLD}
                self.assertEqual(self.command(["put", self.local, REMOTE], files, hook), 2, self.out)
                self.assertEqual(files, {REMOTE: OLD})

    def test_put_older_agent(self):
        self.local.write_bytes(b"new")
        files = {REMOTE: OLD}
        with mock.patch.object(Agent, "proto", 1):
            self.assertEqual(self.command(["put", self.local, REMOTE], files, None), 0, self.out)
        self.assertEqual(files, {REMOTE: b"new"})
        self.assertIn("older", self.out)

    def test_sync(self):
        """only what differs, and a damaged file once more"""
        source = self.dir / "src"
        source.mkdir()
        (source / "A.BIN").write_bytes(b"new")
        (source / "B.BIN").write_bytes(b"same")
        same = "C:\\B.BIN 4 %08x\n" % zlib.crc32(b"same")
        for bad in (), (1,), (1, 2):
            crcs = []

            def loader(typ, answer):
                if typ == T["HELLO"]:
                    return answer[:12] + b"win98rw sync\0"
                if typ == T["CRC"]:
                    crcs.append(typ)
                    if len(crcs) in bad:
                        return bytes(8)
                return b"" if typ == T["QUIT"] else answer
            with self.subTest(bad=bad):
                files = {"?LIST": same.encode(), REMOTE: OLD, "C:\\B.BIN": b"same"}
                code = self.command(["sync", source], files, loader)
                self.assertEqual(code, 0 if len(bad) < 2 else 2, self.out)
                self.assertEqual(files[REMOTE], b"new" if len(bad) < 2 else OLD)
                self.assertEqual(len(files), 3)

    def test_relative_name(self):
        self.local.write_bytes(OLD)
        self.assertEqual(self.get(b"new", local=self.local.name, cwd=self.dir), 0, self.out)
        self.assertEqual(self.local.read_bytes(), b"new")

    def test_screenshot(self):
        rows = os.urandom(8)

        def screen(typ, answer):
            if typ == T["SHOT"]:
                return struct.pack("<IIII", 2, 2, 16, 16)
            return struct.pack("<II", 8, 8) + rows
        for name, start in ("a.png", b"\x89PNG"), ("a.bmp", b"BM"):
            with self.subTest(name=name):
                file = self.dir / name
                file.write_bytes(OLD)
                self.assertEqual(self.command(["shot", file], {}, screen), 0, self.out)
                self.assertTrue(file.read_bytes().startswith(start))
                if name == "a.bmp":
                    self.assertTrue(file.read_bytes().endswith(rows))
        self.assertEqual(len(list(self.dir.iterdir())), 2)

    def test_failed_transfer(self):
        self.refused(data=None, code=2)

        def other(typ, answer):
            return answer[:4] + bytes(4) if typ == T["CRC"] else answer
        self.refused(hook=other, code=2)

    @unittest.skipIf(WINDOWS, "RLIMIT_FSIZE")
    def test_write_fails(self):
        import resource
        import signal

        def limit():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (1 << 16, 1 << 16))
        self.refused(data=bytes(100000), preexec_fn=limit, env={**os.environ, "MONO_DISABLE_SHARED_AREA": "1"})

    @unittest.skipUnless(os.environ.get("W98LINK_FULL"), "W98LINK_FULL")
    def test_disk_full(self):
        self.use(Path(os.environ["W98LINK_FULL"]))
        self.assertLess(shutil.disk_usage(self.dir).free, len(BIG))
        self.refused(data=BIG)

    @unittest.skipUnless(WINDOWS, "Windows")
    def test_read_only(self):
        self.local.write_bytes(OLD)
        self.local.chmod(stat.S_IREAD)
        self.assertEqual(self.get(b"new"), 3, self.out)
        self.assertEqual([p.read_bytes() for p in self.dir.iterdir()], [OLD])
        self.local.chmod(stat.S_IWRITE)

    @unittest.skipUnless(WINDOWS, "Windows")
    def test_open_elsewhere(self):
        self.local.write_bytes(OLD)
        with open(self.local, "rb"):
            self.assertEqual(self.get(b"new"), 3, self.out)
        self.assertEqual([p.read_bytes() for p in self.dir.iterdir()], [OLD])

    @unittest.skipIf(WINDOWS, "a device's name is refused by .NET")
    def test_device(self):
        self.assertEqual(self.get(b"new", local="/dev/fd/1"), 0, self.out)
        self.assertIn("new", self.out)


if __name__ == "__main__":
    unittest.main()
