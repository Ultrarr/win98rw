# SPDX-License-Identifier: GPL-2.0-or-later
"""Check WAITVXD control, continuation and live-context logs without a guest."""
from contextlib import redirect_stdout
import io
from pathlib import Path
import runpy
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
with patch.object(sys, "path", [str(LAB), *sys.path]), patch.dict(sys.modules):
    main = runpy.run_path(str(LAB / "peer_check.py"))["main"]

BASE = "  0xc01a7000 boot_stack_top\n  0xc022c000 _kernel_end = .\n"
LINK = BASE + "  0xc0147498 v14_peer_enter\n  0xc01474b0 v14_peer_resume\n"
TRACE = ("V15 owner=0 peer=1 back=0 trap=c01a6fa4 other=c13abf64 stack=c13ac000 "
         "saved=c13b3d74 restored=c13b3d74 entries=1 signals=1 tokens=0 depth=1028 "
         "peer_depth=1300 free=4191,4191 phys=4259,4259")
CONTROL = ("G10a open\r\nvxdldr: WAITVXD  (WAITVXD) loaded, id 0\n"
           "G10a event WTR source=timer signals=1 returns=1\r\n"
           "G10a thread WGTRP source=timer signals=1 returns=1\r\n"
           "vxdldr: WAITVXD  unloaded\n\r\nG10a done\r\n"
           "dpmi: client exits with code 0\nALL TESTS DONE\n")
PEER = CONTROL.replace("WGTRP source=timer", f"WGPR\n{TRACE}\n source=peer")
PASS = "G10a contexts PASS\r\n"
CONTEXTS = PEER.replace("G10a done", PASS + "G10a done")


class VxdPeer(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.link = Path(tmp.name) / "kernel.map"
        self.log = Path(tmp.name) / "guest.log"

    def check(self, mode, log, link=LINK):
        self.link.write_bytes(link.encode("ascii"))
        self.log.write_bytes(log.encode("ascii"))
        args = ["peer_check.py", mode, str(self.link), str(self.log)]
        with patch.object(sys, "argv", args), redirect_stdout(io.StringIO()) as out:
            main()
        return out.getvalue()

    def test_valid_boots(self):
        self.assertEqual(self.check("control", CONTROL, BASE), "V15 control WGTRP PASS\n")
        # An interrupt or first x87 use can precede the peer's IOCTL.
        for mode, log, entries in (("peer", PEER, 1), ("contexts", CONTEXTS, 3)):
            with self.subTest(mode=mode):
                trace = TRACE.replace("entries=1", f"entries={entries}")
                self.assertEqual(self.check(mode, log.replace(TRACE, trace)), f"{trace}\nV15 {mode} WGPR PASS\n")

    def test_mode_and_map(self):
        for mode, log, link in (
                ("control", CONTROL, LINK), ("control", CONTROL + TRACE, BASE),
                ("control", CONTROL.replace("WGTRP", "WGPR"), BASE),
                ("peer", PEER, BASE), ("peer", PEER, LINK + BASE),
                ("peer", CONTROL, LINK), ("peer", CONTEXTS, LINK),
                ("contexts", PEER, LINK), ("contexts", CONTEXTS.replace(PASS, PASS * 2), LINK),
                ("contexts", PEER + PASS, LINK), ("contexts", CONTEXTS.replace("PASS", "FAIL"), LINK)):
            with self.subTest(mode=mode, log=log, link=link), self.assertRaisesRegex(SystemExit, "^V15 FAIL"):
                self.check(mode, log, link)

    def test_bad_trace_or_incomplete_guest(self):
        for old, new in (
                (TRACE, ""), (TRACE, TRACE + "\n" + TRACE), ("WGPR", "WGTRP"),
                ("source=peer", "source=timer"), ("WTR", "WPR"), ("back=0", "back=1"),
                ("peer=1", "peer=0"), ("entries=1", "entries=0"), ("tokens=0", "tokens=1"),
                ("signals=1 tokens", "signals=2 tokens"), ("trap=c01a6fa4", "trap=c01a6fa8"),
                ("other=c13abf64", "other=c13b3f64"), ("stack=c13ac000", "stack=c13ac004"),
                ("restored=c13b3d74", "restored=c13b3d70"), ("depth=1028", "depth=64"),
                ("peer_depth=1300", "peer_depth=91"), ("4191,4191", "4191,4190"),
                ("4259,4259", "4259,4258"), ("unloaded", "loaded"), ("code 0", "code 1"),
                ("ALL TESTS DONE", ""), ("G10a done", "G10a done\npanic: fault")):
            with self.subTest(old=old, new=new):
                self.assertEqual(PEER.count(old), 1)
                with self.assertRaisesRegex(SystemExit, "^V15 FAIL"):
                    self.check("peer", PEER.replace(old, new))


if __name__ == "__main__":
    unittest.main()
