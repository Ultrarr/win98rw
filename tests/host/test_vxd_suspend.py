# SPDX-License-Identifier: GPL-2.0-or-later
"""Suspending a sleeping or busy controller must not require a parent resume."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "suspend_check.py"))
check, main = checker["check"], checker["main"]

SE = """VC r=7 OIYODW1G1! suspend=0Z term=1 wait=258 code=77PR1C check=0 final=0 code=77 tcode=4294967295LCUK
VC r=8 OIYODW1G1!A suspend=0Z term=1 wait=258 code=77PR1C check=0 final=0 code=77 tcode=4294967295LCUK
VC DONE
"""
LOAD = ("le: EXITVXD.VXD: 1 objects, 24 fixups, DDB at c13c8000\n"
        "le:   object 1 at c13c8000, 588 bytes, flags 2047\n"
        "vxdldr: EXITVXD  (EXITVXD) loaded, id 0\n")
UNLOAD = "vxdldr: EXITVXD  unloaded\n"
VCK = "\nVCK held=0 parked=1 resumed=1 forced=1 pages=1,1 depth="
EXIT = "dpmi: client exits with code 0\nALL TESTS DONE\n"


def boot():
    log = "RESULT: PASS\r\n"
    for n, line in enumerate(SE.splitlines()[:2], 7):
        launch = f'CreateProcess: "C:\\VCTEST.EXE" /VCCHILD{n} -> started\n'
        line = line.replace("OIYO", f"O{LOAD}IY{launch}O")
        depth = "860" if n == 7 else "1024 active=1"
        line = line.replace("PR1C", f"PR1{VCK}{depth} suspended=1\nC")
        log += line.replace("UK", "U" + UNLOAD + "K") + "\r\n"
    return log + "VC DONE\r\n" + EXIT


class VxdSuspend(unittest.TestCase):
    def test_reference(self):
        with TemporaryDirectory() as tmp:
            rw, se = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(boot().encode("ascii"))
            se.write_bytes(SE.replace("\n", "\r\n").encode("ascii"))
            args = ["rw", str(rw), "--reference", str(se)]
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            result = json.loads(out.getvalue())
            self.assertTrue(result["reference"]["exact_order_match"])
            self.assertEqual(result["traces"], result["reference"]["traces"])
            sleeping, busy = result["rounds"]
            self.assertEqual([sleeping["round"], busy["round"]], [7, 8])
            self.assertNotIn("active", sleeping)
            self.assertEqual(busy["active"], 1)
            for row in (sleeping, busy):
                self.assertEqual((row["suspend"], row["suspended"], row["user_returns"]), (0, 1, 0))
                self.assertEqual((row["wait"], row["check"], row["final"], row["code"]), (258, 0, 0, 77))
                self.assertEqual((row["pages"], row["forced"]), ([1, 1], 1))
            with self.assertRaisesRegex(SystemExit, "VC FAIL reference"):
                main(["se", str(se), "--reference", str(se)])
            se.write_bytes(SE.replace("check=0", "check=258 resume=1").encode("ascii"))
            with self.assertRaisesRegex(SystemExit, "VC FAIL se"):
                main(args)

    def reject(self, text, mode, changes):
        for old, new in changes:
            with self.subTest(mode=mode, old=old, new=new):
                self.assertIn(old, text)
                with self.assertRaises(ValueError):
                    check(text.replace(old, new, 1), mode)

    def test_protocol(self):
        for mode, text in (("rw", boot()), ("se", SE)):
            with self.assertRaises(ValueError):
                check(text, "se" if mode == "rw" else "rw")
            self.reject(text, mode, (
                ("r=7", "r=8"), ("r=8", "r=7"), ("G1!", "!"), ("!A", "!"), ("! ", "!A "),
                ("suspend=0", "suspend=1"), ("suspend=0", "suspend=0 suspend=0"),
                ("tcode=4294967295", "tcode=77"), ("term=1", "term=0"), ("wait=258", "wait=0"), ("code=77", "code=259"),
                ("PR1", "PR1PR1"), ("PR1", "PPR1"), ("PR1", "PR1X"), ("PR1", "XPR1"),
                ("check=0", "check=258 resume=1"), ("check=0", "check=0 resume=0"),
                ("final=0", "final=258"), ("final=0 code=77", "final=0 code=0"),
                ("LCU", "LU"), ("VC DONE", "VC DONE\nVC DONE")))
            for extra in ("VC r=7", "VC FAIL", "PANIC:", "VD DONE", "resume=1", "RESULT: FAIL"):
                with self.assertRaises(ValueError):
                    check(extra + "\n" + text, mode)
            first, _, rest = text.partition("VC r=8")
            for wrong in (first + first + "VC r=8" + rest, first + "VC DONE\n", text + text):
                with self.assertRaises(ValueError):
                    check(wrong, mode)

    def test_kernel(self):
        self.reject(boot(), "rw", (
            (LOAD, ""), (UNLOAD, ""), ("object 1 at c13c8000", "object 1 at c13c9000"),
            ("/VCCHILD8", "/VCCHILD7"), ("held=0", "held=1"), ("parked=1", "parked=2"),
            ("resumed=1", "resumed=0"), ("forced=1", "forced=0"), ("pages=1,1", "pages=1,0"),
            (" suspended=1", ""), (" suspended=1", " suspended=0"),
            ("860 suspended=1", "860 active=1 suspended=1"), (" active=1", ""),
            ("active=1 suspended=1", "suspended=1 active=1"),
            ("PR1" + VCK, "PR1C" + VCK), ("depth=860", "depth=0"), ("depth=1024", "depth=3776"),
            ("exits with code 0", "exits with code 1"), (EXIT, "")))
        for depth in (1, 900, 3775):
            rows = check(boot().replace("depth=1024", f"depth={depth}"), "rw")["rounds"]
            self.assertEqual(rows[1]["depth"], depth)

    def test_primary_handles(self):
        first = "VC primary=1 YT suspend=0 wait=258 resume=1 process=37 thread=37\n"
        second = "VC primary=2 YT old=37 suspend=0 wait=258 resume=1 process=58 thread=4294967295\n"
        se = first + second + "VC DONE\n"
        rw = "RESULT: PASS\n" + se + EXIT
        for n in (1, 2):
            rw = rw.replace(f"primary={n} YT", f'primary={n} YCreateProcess: "C:\\VCTEST.EXE" /PRIMARY{n} -> started\nT')
        self.assertEqual(check(rw, "rw", True)["rounds"], check(se, "se", True)["rounds"])
        for source, mode in ((rw, "rw"), (se, "se")):
            for a, b in (("resume=1", "resume=0"), ("wait=258", "wait=0"),
                         ("old=37", "old=58"), ("thread=4294967295", "thread=58"),
                         ("thread=37", "thread=259"), ("primary=2", "primary=1")):
                with self.subTest(mode=mode, field=a), self.assertRaises(ValueError):
                    check(source.replace(a, b), mode, True)
            with self.assertRaises(ValueError):
                check(source, mode)
