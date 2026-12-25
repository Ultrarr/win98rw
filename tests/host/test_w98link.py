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
PART = "C:\\W98LINK.TMP"
OLD = b"old one"


class Agent(threading.Thread):
    """The agent's HELLO, READ, WRITE, DEL, CRC and REPLACE on a socket;
    hook(type, answer) may change an answer's payload or return an error
    code. As if the disk were full, a file has at most room bytes."""

    proto, room, errors = 2, 1 << 30, ()
    damage = None                       # the answer with this number (from 1) comes damaged

    def __init__(self, sock, files, hook):
        super().__init__(daemon=True)
        self.sock, self.files, self.hook, self.sent = sock, files, hook, 0

    def answer(self, typ, p):
        if typ == T["HELLO"]:
            return struct.pack("<III", self.proto, 1100, 1024) + b"an agent\0"
        if typ == T["REPLACE"]:
            part, name = p[:-1].decode().split("\0")
            self.files[name] = self.files.pop(part)
            return b""
        if typ == T["DEL"]:
            return 2 if self.files.pop(p[:-1].decode(), None) is None else b""
        if typ == T["WRITE"]:
            off, flags, n = struct.unpack_from("<IIH", p)
            name, data = p[10:10 + n - 1].decode(), p[10 + n:]
            if flags & 2:
                data = w98link.lz4_unpack(data[4:], struct.unpack_from("<I", data)[0])
            old = b"" if flags & 1 else self.files[name]
            if off + len(data) > self.room:
                return 112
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
        with contextlib.suppress(w98link.AgentError, OSError), self.sock:
            while True:
                link.pump(5)
                while frame := link.frame():
                    typ, seq, p = frame
                    a = self.answer(typ, p)
                    a = self.hook(typ, a) if self.hook else a
                    a, typ = (struct.pack("<I", a), 0xFF) if isinstance(a, int) else \
                        (a, 0xFF if typ in self.errors else typ | 0x80)
                    f = struct.pack("<BBH", typ, seq, len(a)) + a
                    f = b"\xa5\x5a" + f + struct.pack("<I", zlib.crc32(f))
                    self.sent += 1
                    # another length: the client waits for a rest that never comes
                    self.sock.sendall(f[:5] + b"\4" + f[6:] if self.sent == self.damage else f)


answer = Agent.answer


def refuse_replace(agent, typ, p):
    return 5 if typ == T["REPLACE"] else answer(agent, typ, p)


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

    def test_get_damaged_answer(self):
        with mock.patch.object(Agent, "damage", 1):
            self.assertEqual(self.command("get", REMOTE, self.local, files={REMOTE: b"new"}), 0)
        self.assertEqual(self.local.read_bytes(), b"new")

    def test_text(self):
        """a panic's text is shown, a damaged frame's bytes are not"""
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            show = w98link.Text()
            for part in b"\xa5\x5aab\x00c", b"\x80PAN", b"IC: a test ", b"panic\r\n\xff12\x01":
                show(part)
        self.assertEqual(err.getvalue(), "PANIC: a test panic\r\n")

    def test_follow_restart(self):
        """log --follow: a broken link goes on where it was, a restarted
        machine's log is read from its start"""
        class Stop(Exception):
            pass
        ours, theirs = socket.socketpair()
        self.addCleanup(ours.close)
        self.addCleanup(theirs.close)
        link = w98link.Link(None, sock=ours)
        logs = [b"first boot, " * 9, None, b"first boot, " * 9 + b"more", None, b"second boot"]
        out = []

        def log(pos=0):
            if not logs:
                raise Stop
            if logs[0] is None:
                logs.pop(0)
                raise w98link.AgentError("cut")
            text = logs[0][pos:]
            if pos == len(logs[0]):
                logs.pop(0)
            return pos + len(text), text
        with mock.patch.object(link, "log", log), mock.patch("time.sleep"), \
                contextlib.redirect_stderr(io.StringIO()), self.assertRaises(Stop):
            link.follow(out.append)
        self.assertEqual(b"".join(out), b"first boot, " * 9 + b"more" + b"second boot")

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
            for files in {}, {REMOTE: OLD}, {REMOTE: OLD, PART: b"cut off"}:
                with self.subTest(size=len(data), files=files):
                    self.local.write_bytes(data)
                    self.assertEqual(self.command("put", self.local, REMOTE, files=files), 0)
                    self.assertEqual(self.files, {REMOTE: data})

    def test_put_name(self):
        """the file on its way is in the folder of the new one"""
        self.local.write_bytes(b"new")
        for remote, part in ("C:\\D\\A.BIN", "C:\\D\\W98LINK.TMP"), ("C:/D/A.BIN", "C:/D/W98LINK.TMP"), \
                ("C:A.BIN", "C:W98LINK.TMP"), ("A.BIN", "W98LINK.TMP"):
            with self.subTest(remote=remote):
                seen = set()

                def look(typ, answer):
                    seen.update(self.files)
                    return answer
                self.assertEqual(self.command("put", self.local, remote, hook=look), 0)
                self.assertEqual(seen, {remote, part})
        self.assertEqual(self.command("put", self.local, PART), 1)
        self.assertEqual(self.files, {})

    def put_refused(self, message, data=bytes(5000), **options):
        """put fails, and the file there stays as it was, alone"""
        for files in {}, {REMOTE: OLD}:
            with self.subTest(files=files):
                before = dict(files)
                self.local.write_bytes(data)
                self.assertEqual(self.command("put", self.local, REMOTE, files=files, **options), 1)
                self.assertIn(message, self.out.getvalue())
                self.assertEqual(self.files, before)

    def test_put_differs(self):
        def lose(typ, answer):
            if typ == T["WRITE"]:
                self.files[PART] = self.files[PART][:100]
            return answer
        self.put_refused(REMOTE + " differs", hook=lose)

    def test_put_fails(self):
        self.put_refused("agent error 23", hook=lambda typ, answer: 23 if typ == T["CRC"] else answer)
        with mock.patch.object(Agent, "room", 9000):
            self.put_refused("agent error 112", data=os.urandom(10000))
        # REPLACE did nothing
        with mock.patch.object(Agent, "answer", refuse_replace):
            self.put_refused("agent error 5")

    def test_put_old_file_left(self):
        """the agent could not give the old file its name back"""
        def left(agent, typ, p):
            return struct.pack("<I", 31) + b"C:\\WL1234.TMP\0" if typ == T["REPLACE"] else answer(agent, typ, p)
        self.local.write_bytes(b"new")
        with mock.patch.object(Agent, "answer", left), mock.patch.object(Agent, "errors", (T["REPLACE"],)):
            self.assertEqual(self.command("put", self.local, REMOTE, files={REMOTE: OLD}), 1)
        self.assertIn("agent error 31: the old file is now C:\\WL1234.TMP", self.out.getvalue())

    def test_put_link_breaks(self):
        """the link breaks before each request in turn: the old file or the
        whole new one, never a part"""
        data = os.urandom(3000)
        self.local.write_bytes(data)
        results = set()
        for last in range(1, 8):
            calls = []

            def cut(typ, answer):
                calls.append(typ)
                if len(calls) >= last:
                    raise OSError("cut")
                return answer
            code = self.command("put", self.local, REMOTE, files={REMOTE: OLD}, hook=cut)
            self.assertIn(self.files[REMOTE], (OLD, data))
            self.assertTrue(code or self.files == {REMOTE: data})
            results.add((code, self.files[REMOTE] == data))
        self.assertEqual(results, {(1, False), (1, True), (0, True)})

    def test_put_older_agent(self):
        self.local.write_bytes(b"new")
        err = io.StringIO()
        with mock.patch.object(Agent, "proto", 1), contextlib.redirect_stderr(err):
            self.assertEqual(self.command("put", self.local, REMOTE, files={REMOTE: OLD}), 0)
        self.assertEqual(self.files, {REMOTE: b"new"})
        self.assertIn("older", err.getvalue())

    def sync(self, hook=None):
        ours, theirs = socket.socketpair()
        self.addCleanup(ours.close)
        self.addCleanup(theirs.close)
        Agent(theirs, self.files, hook).start()
        return w98link.sync(w98link.Link(None, sock=ours), {REMOTE: b"new", "C:\\B.BIN": b"same"}, say=lambda s: None)

    def test_sync(self):
        """only what differs, and a damaged file once more"""
        same = "C:\\B.BIN 4 %08x\n" % zlib.crc32(b"same")
        crcs = []

        def loader(typ, answer):
            if typ == T["HELLO"]:
                return answer[:12] + b"win98rw sync\0"
            if typ == T["CRC"]:
                crcs.append(typ)
                if len(crcs) in bad:
                    return bytes(8)
            return b"" if typ == T["QUIT"] else answer
        for bad in (), (1,), (1, 2):
            with self.subTest(bad=bad):
                crcs.clear()
                self.files = {"?LIST": same.encode(), REMOTE: OLD, "C:\\B.BIN": b"same"}
                if len(bad) < 2:
                    self.assertEqual(self.sync(loader), 1)
                else:
                    with self.assertRaises(w98link.Differs):
                        self.sync(loader)
                self.assertEqual(self.files, {"?LIST": same.encode(), REMOTE: b"new" if len(bad) < 2 else OLD,
                                              "C:\\B.BIN": b"same"})

    def test_put_missing_local(self):
        self.assertEqual(self.command("put", self.local, REMOTE), 1)
        self.assertEqual(self.files, {})


if __name__ == "__main__":
    unittest.main()
