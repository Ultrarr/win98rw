# SPDX-License-Identifier: GPL-2.0-or-later
from contextlib import redirect_stdout
import io
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch


main = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/bench/stack.py"))["main"]


class StackSamples(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.link = Path(temp.name) / "kernel.map"
        self.log = Path(temp.name) / "guest.log"
        self.link.write_bytes(b"  0xc01a5000    boot_stack_top\r\n")
        self.fields = ("C01A4C70 C01A4C60 C01A4AC4 C01A4AA4 C01A4AA4 C01A4C60 C01A4C70 "
                       "C01A4D20 C01A4DA8 C01A4FB8 C01A4D20 C01A4DA8 C01A4FB8 C01A4FB8")
        self.ok = (f"S11 00000001 {self.fields}\r\nS11 00000002 {self.fields}\r\n"
                   "DIOCTEST: two VMM time-outs signalled two waits: PASS\r\n"
                   "DIOCTEST: PASS\r\nALL TESTS DONE\r\n")

    def check_log(self, data):
        self.log.write_bytes(data.encode("ascii"))
        out = io.StringIO()
        with patch("sys.argv", ["stack.py", str(self.link), str(self.log)]), redirect_stdout(out):
            main()
        return out.getvalue()

    def test_two_waits(self):
        self.assertEqual(self.check_log(self.ok).count("sampled_max=1372"), 2)

    def test_frame_and_objects(self):
        for old, new in (("C01A4FB8", "C01A4FB4"),  # all client pointers agree but shifted
                         ("C01A4D20", "C01A4D21"), ("C01A4DA8", "C01A4DAA"),
                         ("C01A4DA8", "C01A4D20"), ("C01A4DA8", "C01A4D4C"),
                         ("C01A4D20", "C01A4F78"), ("C01A4DA8", "C01A4FA4"),
                         ("C01A4DA8", "C01A4C70")):
            with self.subTest(old=old, new=new), self.assertRaises(SystemExit):
                self.check_log(self.ok.replace(old, new))
        # Both objects may end exactly where the next one begins.
        adjacent = self.ok.replace("C01A4D20", "C01A4F70").replace("C01A4DA8", "C01A4FA0")
        self.assertEqual(self.check_log(adjacent).count("sampled_max=1372"), 2)

    def test_nearby_map(self):
        self.link.write_text("0xc01a6000 boot_stack_top\n")
        with self.assertRaisesRegex(SystemExit, "client frame"):
            self.check_log(self.ok)
        self.link.write_text("0xc01a5004 boot_stack_top\n")
        with self.assertRaisesRegex(SystemExit, "invalid boot_stack_top"):
            self.check_log(self.ok.replace("C01A4FB8", "C01A4FBC"))

    def test_incomplete_or_changed(self):
        for bad in (self.ok.replace("00000002 ", "00000001 "), self.ok.replace("ALL TESTS DONE", ""),
                    self.ok + "watchdog: end", self.ok + "PANIC: stopped",
                    self.ok.replace("C01A4FB8", "C01A4FB4", 1),
                    self.ok.replace("C01A4AA4", "C01A4AA0", 1),
                    self.ok.replace("C01A4C60", "C0100000"),
                    self.ok.replace("C01A4D20 ", "", 1)):
            with self.subTest(log=bad), self.assertRaises(SystemExit):
                self.check_log(bad)
        self.link.write_text("0xc01b5000 boot_stack_top\n")
        with self.assertRaises(SystemExit):
            self.check_log(self.ok)
