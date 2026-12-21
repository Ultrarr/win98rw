# SPDX-License-Identifier: GPL-2.0-or-later
"""Two independent EXITVXD / EXITVXB process waits, with or without the last post."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "dual_check.py"))
check, main = checker["check"], checker["main"]

COMMON = ("VD OIYODW1G1!OIYODW2G2!Z1 term=1Z2 term=1 wait1=258 code=77 wait2=258 code=78"
          "PR2C final2=0 code=78L2CUK mid1=258 code=77")
DONE = COMMON + "PR1C final1=0 code=77L1CUK\nVD DONE\n"
HELD = COMMON + " late1=258 code=77 ms=31789\nVD HELD\n"
EXIT = "dpmi: client exits with code 0\nALL TESTS DONE\n"
VCK = "\nVCK held=0 parked=1 resumed=1 forced=1 pages=1,1 depth=1024"


def boot(lost=False):
    log = HELD.replace("31789", "31501") if lost else DONE + EXIT
    for i, driver, base in ((1, "EXITVXD", "c13c8000"), (2, "EXITVXB", "c13c9000")):
        load = (f"le: {driver}.VXD: 1 objects, 24 fixups, DDB at {base}\n"
                f"le:   object 1 at {base}, 588 bytes, flags 2047\n"
                f"vxdldr: {driver}  ({driver}) loaded, id 0\n")
        launch = f'CreateProcess: "C:\\VDTEST.EXE" /VDCHILD{i} -> started\n'
        log = log.replace(f"OIYODW{i}", f"O{load}IY{launch}ODW{i}")
        if lost and i == 1:
            continue
        counter = VCK + (" peers=1 waiting=1\n" if i == 2 else "\n")
        log = log.replace(f"PR{i}C", f"PR{i}{counter}C")
        log = log.replace(f"L{i}CUK", f"L{i}CUvxdldr: {driver}  unloaded\nK")
    return "RESULT: PASS\r\n" + log


class VxdDual(unittest.TestCase):
    def test_reference(self):
        with TemporaryDirectory() as tmp:
            rw, se = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            for lost in (False, True):
                rw.write_bytes(boot(lost).encode("ascii"))
                se.write_bytes((HELD if lost else DONE).replace("\n", "\r\n").encode("ascii"))
                args = ["rw", str(rw), "--reference", str(se)] + (["--lost"] if lost else [])
                with redirect_stdout(io.StringIO()) as out:
                    main(args)
                result = json.loads(out.getvalue())
                self.assertTrue(result["reference"]["exact_order_match"])
                self.assertEqual(result["reference"]["differences"], [])
                self.assertEqual(result["order"], "2" if lost else "21")
                first, second = result["children"]
                self.assertEqual((first["mid"], second["final"], result["user_returns"]), (258, 0, 0))
                self.assertEqual((second["peers"], second["waiting"], second["pages"]), (1, 1, [1, 1]))
                if lost:
                    self.assertEqual((result["ms"], result["reference"]["ms"]), (31501, 31789))
                    self.assertEqual(first["late"], 258)
                    self.assertNotIn("final", first)
                    self.assertNotIn("pages", first)
                else:
                    self.assertEqual((first["final"], first["forced"]), (0, 1))
                    self.assertNotIn("ms", result)
                se.write_bytes((DONE if lost else HELD).encode("ascii"))
                with self.assertRaisesRegex(SystemExit, "VD FAIL se"):
                    main(args)
            with self.assertRaisesRegex(SystemExit, "VD FAIL reference"):
                main(["se", str(se), "--reference", str(se)])

    def reject(self, text, mode, lost, changes):
        for old, new in changes:
            with self.subTest(mode=mode, lost=lost, old=old, new=new):
                self.assertIn(old, text)
                with self.assertRaises(ValueError):
                    check(text.replace(old, new, 1), mode, lost)

    def test_protocol(self):
        for lost in (False, True):
            for mode, text in (("rw", boot(lost)), ("se", HELD if lost else DONE)):
                for other in ("rw", "se"):
                    with self.assertRaises(ValueError):
                        check(text, other, lost if other != mode else not lost)
                self.reject(text, mode, lost, (
                    ("W1G1!", "W1!"), ("W2G2!", "W1G1!"), ("!Z1", "!XZ1"),
                    ("Z1 term=1", "Z1 term=0"), ("Z2 term=1", ""),
                    ("wait1=258", "wait1=0"), ("wait2=258", "wait2=0"),
                    ("code=77", "code=78"), ("code=78", "code=77"),
                    ("PR2", "PPR2"), ("PR2", "PR1"), ("PR2", "PR2X"),
                    ("final2=0", "final2=258"), ("L2CU", "L2C"),
                    ("mid1=258", "mid1=0"), ("mid1=258 code=77", "mid1=258 code=78")))
                for prefix in ("VD DONE", "VCK", "EXITVXB", "VC r=1", "RESULT: FAIL", "PANIC:"):
                    with self.assertRaises(ValueError):
                        check(prefix + "\n" + text, mode, lost)

    def test_kernel(self):
        for lost in (False, True):
            self.reject(boot(lost), "rw", lost, (
                ("EXITVXB.VXD", "EXITVXD.VXD"), ("(EXITVXB)", "(EXITVXD)"),
                ("object 1 at c13c9000", "object 1 at c13c8000"),
                ("/VDCHILD2", "/VDCHILD1"), ("held=0", "held=1"),
                ("parked=1", "parked=2"), ("resumed=1", "resumed=0"),
                ("forced=1", "forced=0"), ("pages=1,1", "pages=1,0"),
                ("depth=1024", "depth=0"), (" peers=1 waiting=1", ""),
                ("waiting=1", "waiting=0"), ("peers=1", "peers=2"),
                ("EXITVXB  unloaded", "EXITVXD  unloaded")))
            with self.assertRaises(ValueError):
                check(boot(lost).replace("c13c9000", "c13c8000"), "rw", lost)
        self.reject(boot(), "rw", False, (
            (VCK + "\n", ""), (VCK + "\n", VCK + " peers=1 waiting=1\n"),
            ("exits with code 0", "exits with code 1"), (EXIT, "")))

    def test_completion(self):
        for mode, text in (("rw", boot()), ("se", DONE)):
            self.reject(text, mode, False, (
                ("PR1", "PR1X"), ("PR1", ""), ("final1=0", "final1=258"),
                ("L1CU", "L1U"), ("VD DONE", "VD HELD")))
        for mode, text in (("rw", boot(True)), ("se", HELD)):
            ms = str(check(text, mode, True)["ms"])
            self.reject(text, mode, True, (
                ("late1=258", "late1=0"), ("late1=258 code=77", "late1=258 code=259"),
                (ms, "31500"), (ms, "120001"), (ms, "0"), (" ms=" + ms, ""),
                ("VD HELD", "VD DONE"), ("VD HELD", "PR1C\nVD HELD")))
            for tail in ("X", "PR1", "VD HELD\n", EXIT, "ALL TESTS DONE\n"):
                with self.assertRaises(ValueError):
                    check(text + tail, mode, True)
