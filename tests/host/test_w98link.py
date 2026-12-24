"""Check w98link.py's file commands against an agent in memory (docs/W98LINK.md)."""

import contextlib
import io
import os
from pathlib import Path
import socket
import struct
import sys
import tempfile
import threading
import unittest
from unittest import mock
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import w98link  # noqa: E402

T = w98link.T
REMOTE = "C:\\A.BIN"
OLD = b"old one"


class Agent(threading.Thread):
    """The agent's READ, WRITE and CRC on a socket; hook(type, answer)
    may change an answer's payload or return an error code."""

    def __init__(self, sock, files, hook):
        super().__init__(daemon=True)
        self.sock, self.files, self.hook = sock, files, hook

    def answer(self, typ, p):
        if typ == T["WRITE"]:
            off, flags, n = struct.unpack_from("<IIH", p)
            name, data = p[10:10 + n - 1].decode(), p[10 + n:]
            if flags & 2:
                data = w98link.lz4_unpack(data[4:], struct.unpack_from("<I", data)[0])
            old = b"" if flags & 1 else self.files[name]
            self.files[name] = old[:off] + data
            return struct.pack("<I", len(data))
        if typ == T["READ"]:
            off, n = struct.unpack_from("<II", p)
            data = self.files.get(p[8:-1].decode())
        else:
            data = self.files.get(p[:-1].decode())
        if data is None:
            return 2
        if typ == T["READ"]:
            return struct.pack("<I", len(data)) + data[off:off + n]
        return struct.pack("<II", len(data), zlib.crc32(data))

    def run(self):
        link = w98link.Link(None, raw=lambda b: None, sock=self.sock)
        with contextlib.suppress(w98link.AgentError, OSError):
            while True:
                link.pump(5)
                while frame := link.frame():
                    typ, seq, p = frame
                    a = self.answer(typ, p)
                    a = self.hook(typ, a) if self.hook else a
                    typ, a = (0xFF, struct.pack("<I", a)) if isinstance(a, int) else (typ | 0x80, a)
                    f = struct.pack("<BBH", typ, seq, len(a)) + a
                    self.sock.sendall(b"\xa5\x5a" + f + struct.pack("<I", zlib.crc32(f)))


class FilesTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.dir = Path(folder.name)
        self.local = self.dir / "a.bin"

    def command(self, *args, files=None, hook=None):
        """main() with its port joined to an agent: the exit code"""
        ours, theirs = socket.socketpair()
        self.addCleanup(ours.close)
        self.addCleanup(theirs.close)
        self.files = files if files is not None else {}
        Agent(theirs, self.files, hook).start()
        link = w98link.Link(None, sock=ours)
        self.out = io.StringIO()
        with mock.patch.object(w98link, "Link", return_value=link), \
                mock.patch.object(sys, "argv", ["w98link.py", "port", *map(str, args)]), \
                contextlib.redirect_stdout(self.out):
            return w98link.main()

    def refused(self, data=bytes(3000), hook=None, message=""):
        """get fails, and the local file and its folder stay as they were"""
        for old in OLD, None:
            with self.subTest(old=old):
                self.local.unlink(missing_ok=True)
                if old is not None:
                    self.local.write_bytes(old)
                files = {} if data is None else {REMOTE: data}
                self.assertEqual(self.command("get", REMOTE, self.local, files=files, hook=hook), 1)
                self.assertIn("w98link: FAIL", self.out.getvalue())
                self.assertIn(message, self.out.getvalue())
                self.assertEqual([p.read_bytes() for p in self.dir.iterdir()], [] if old is None else [old])

    def test_get(self):
        for size in 0, 1, 1024, 1025, 5000:
            for old in None, OLD:
                with self.subTest(size=size, old=old):
                    self.local.unlink(missing_ok=True)
                    if old is not None:
                        self.local.write_bytes(old)
                    data = os.urandom(size)
                    self.assertEqual(self.command("get", REMOTE, self.local, files={REMOTE: data}), 0)
                    self.assertEqual(self.local.read_bytes(), data)
                    self.assertEqual(list(self.dir.iterdir()), [self.local])

    def test_get_keeps_mode_and_link(self):
        self.local.write_bytes(OLD)
        self.local.chmod(0o640)
        link = self.dir / "link"
        link.symlink_to(self.local)
        self.assertEqual(self.command("get", REMOTE, link, files={REMOTE: b"new"}), 0)
        self.assertTrue(link.is_symlink())
        self.assertEqual(self.local.read_bytes(), b"new")
        self.assertEqual(self.local.stat().st_mode & 0o777, 0o640)

    def test_get_to_a_device(self):
        self.assertEqual(self.command("get", REMOTE, os.devnull, files={REMOTE: b"new"}), 0)
        self.assertFalse(Path(os.devnull).is_file())

    def test_get_missing(self):
        self.refused(data=None, message="agent error 2")

    def test_get_read_error(self):
        reads = []

        def second_fails(typ, answer):
            reads.append(typ)
            return 23 if len(reads) % 2 == 0 else answer
        self.refused(hook=second_fails, message="agent error 23")

    def test_get_empty_block(self):
        def cut(typ, answer):
            return answer[:4] if typ == T["READ"] else answer
        self.refused(hook=cut, message="0 bytes came, the file has 3000")

    def test_get_size_differs(self):
        def longer(typ, answer):
            size, crc = struct.unpack_from("<II", answer)
            return struct.pack("<II", size + 1, crc) if typ == T["CRC"] else answer
        self.refused(hook=longer, message="differs")

    def test_get_crc_differs(self):
        def other(typ, answer):
            size, crc = struct.unpack_from("<II", answer)
            return struct.pack("<II", size, crc ^ 1) if typ == T["CRC"] else answer
        self.refused(hook=other, message="differs")

    def test_get_crc_fails(self):
        self.refused(hook=lambda typ, answer: 23 if typ == T["CRC"] else answer, message="agent error 23")

    def test_get_write_fails(self):
        with mock.patch.object(w98link.os, "fsync", side_effect=OSError(28, "No space left on device")):
            self.refused(message="No space left")
        with mock.patch.object(w98link.os, "replace", side_effect=PermissionError(13, "Permission denied")):
            self.refused(message="Permission denied")

    def test_put(self):
        for data in b"", b"x", os.urandom(5000), b"win98rw " * 3000:
            with self.subTest(size=len(data)):
                self.local.write_bytes(data)
                self.assertEqual(self.command("put", self.local, REMOTE), 0)
                self.assertEqual(self.files, {REMOTE: data})

    def test_put_differs(self):
        self.local.write_bytes(bytes(5000))

        def lose(typ, answer):
            if typ == T["WRITE"]:
                self.files[REMOTE] = self.files[REMOTE][:100]
            return answer
        self.assertEqual(self.command("put", self.local, REMOTE, hook=lose), 1)
        self.assertIn("differs", self.out.getvalue())

    def test_put_missing_local(self):
        self.assertEqual(self.command("put", self.local, REMOTE), 1)
        self.assertEqual(self.files, {})


if __name__ == "__main__":
    unittest.main()
