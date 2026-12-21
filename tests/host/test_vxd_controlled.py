# SPDX-License-Identifier: GPL-2.0-or-later
"""EXITVXD returns before and after a parent's termination request."""
from contextlib import redirect_stdout
import io
from itertools import permutations
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "controlled_check.py"))
check, main = checker["check"], checker["main"]

SE = """VC r=1 OIYODW1G1!PR1XZ term=1C final=0 code=77LCUK
VC r=2 OIYODW1G1!Z term=1 wait=258 code=77PR1C final=0 code=77LCUK
VC r=3 OIYODW1G1W2G2W3G3!Z term=1 wait=258 code=77PR1PR2 mid=258 code=77PR3C final=0 code=77LCUK
VC r=4 OIYODW1G1W2G2W3G3!PR1XZ term=1 wait=258 code=77PR2 mid=258 code=77PR3C final=0 code=77LCUK
VC r=5 OIYODW1G1!AZ term=1 wait=258 code=77PR1C final=0 code=77LCUK
VC DONE
"""
LOAD = ("le: EXITVXD.VXD: 1 objects, 28 fixups, DDB at c13b9000\n"
        "le:   object 1 at c13b9000, 620 bytes, flags 2047\n"
        "vxdldr: EXITVXD  (EXITVXD) loaded, id 0\n")
UNLOAD = "vxdldr: EXITVXD  unloaded\n"
LATE = ("VC r=6 OIYODW1G1!Z term=1 wait=258 code=77LCOK late=258 code=77 ms=31500"
        "PR1C final=0 code=77LCUK\nVC DONE\n")


def late_boot():
    return ('VC r=6 O' + LOAD + 'IYCreateProcess: "C:\\VCTEST.EXE" /VCCHILD6 -> started\n'
            'ODW1G1!Z term=1 wait=258 code=77LCOK late=258 code=77 ms=31999PR1\n'
            'VCK held=0 parked=1 resumed=1 forced=1 pages=1,1 depth=1024\n'
            'C final=0 code=77LCU' + UNLOAD + 'K\r\nVC DONE\r\n'
            'dpmi: client exits with code 0\nALL TESTS DONE\r\n')


def boot():
    lines = ["RESULT: PASS\r\n"]
    for i, line in enumerate(SE.splitlines()[:-1], 1):
        n = (1, 1, 3, 3, 1)[i - 1]
        forced = (0, 1, 3, 2, 1)[i - 1]
        launch = f'CreateProcess: "C:\\VCTEST.EXE" /VCCHILD{i} -> started\n'
        depth = "1024 active=1" if i == 5 else "860"
        counters = f"\nVCK held=0 parked={n} resumed={n} forced={forced} pages={n},{n} depth={depth}\n"
        line = line.replace("Z term=1C", "ZC term=1")
        line = line.replace("OIYO", "O" + LOAD + "IY" + launch + "O")
        close = "C term=" if i == 1 else "C final="
        line = line.replace(close, counters + close)
        lines.append(line.replace("UK", "U" + UNLOAD + "K") + "\r\n")
    return "".join(lines) + "VC DONE\r\ndpmi: client exits with code 0\nALL TESTS DONE\r\n"


class VxdControlled(unittest.TestCase):
    def test_late_reference(self):
        with TemporaryDirectory() as tmp:
            rw, se = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(late_boot().encode("ascii"))
            se.write_bytes(LATE.encode("ascii"))
            args = ["rw", str(rw), "--late", "--reference", str(se)]
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            result = json.loads(out.getvalue())
            row, = result["rounds"]
            self.assertEqual((row["round"], row["ms"], row["late"], row["forced"]), (6, 31999, 258, 1))
            self.assertNotIn("active", row)
            self.assertEqual(result["reference"]["ms"], 31500)
            self.assertTrue(result["reference"]["exact_order_match"])
            self.assertEqual(result["reference"]["differences"], [])
            se.write_bytes(SE.encode("ascii"))
            with self.assertRaisesRegex(SystemExit, "VC FAIL se"):
                main(args)

    def test_late_only(self):
        for mode, text, standard, ms in (("se", LATE, SE, "31500"), ("rw", late_boot(), boot(), "31999")):
            for value in (31000, 120000):
                row, = check(text.replace(ms, str(value)), mode, late=True)["rounds"]
                self.assertEqual(row["ms"], value)
            with self.assertRaises(ValueError):
                check(text, mode)
            for mixed in (standard, standard + text, text + standard, text + text):
                with self.assertRaises(ValueError):
                    check(mixed, mode, late=True)
            for old, new in ((ms, "30999"), (ms, "120001"), (ms, ""), (ms, "031500"),
                             ("LCOK", "LCUOK"), ("LCOK", "LCOIK"), ("LCOK", "LOK"),
                             ("late=258", "late=0"), ("late=258 code=77", "late=258 code=259"),
                             ("PR1", "PR1X"), ("PR1", "PR1PR1"), ("!Z", "!AZ"),
                             ("wait=258", "wait=0"), ("final=0", "final=258")):
                self.assertIn(old, text)
                with self.subTest(mode=mode, old=old, new=new), self.assertRaises(ValueError):
                    check(text.replace(old, new, 1), mode, late=True)
        for old, new in (("/VCCHILD6", "/VCCHILD2"), ("forced=1", "forced=0"),
                         ("depth=1024", "depth=1024 active=1"), ("pages=1,1", "pages=1,0"),
                         (UNLOAD, ""), ("LCOK", "LCO" + LOAD + "IK")):
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                check(late_boot().replace(old, new), "rw", late=True)

    def test_reference(self):
        with TemporaryDirectory() as tmp:
            rw, se = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(boot().encode("ascii"))
            se.write_bytes(SE.replace("\n", "\r\n").encode("ascii"))
            args = ["rw", str(rw), "--reference", str(se)]
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            result = json.loads(out.getvalue())
            ref = result["reference"]
            self.assertFalse(ref["exact_order_match"])
            self.assertTrue(ref["return_order_match"])
            self.assertEqual(ref["differences"], [dict(round=1, field="close_before_term_log",
                                                       observed=True, reference=False)])
            rows = result["rounds"]
            self.assertEqual([r["forced"] for r in rows], [0, 1, 3, 2, 1])
            self.assertEqual([r["user_returns"] for r in rows], [1, 0, 0, 1, 0])
            self.assertEqual([r["pages"] for r in rows], [[1, 1], [1, 1], [3, 3], [3, 3], [1, 1]])
            self.assertEqual([r["order"] for r in rows], ["1", "1", "123", "123", "1"])
            self.assertEqual([r["mid"] for r in rows[2:4]], [258, 258])
            self.assertEqual(rows[4]["active"], 1)
            self.assertEqual(rows[4]["depth"], 1024)
            se.write_bytes(SE.replace("Z term=1C", "ZC term=1").encode("ascii"))
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            self.assertTrue(json.loads(out.getvalue())["reference"]["exact_order_match"])
            se.write_bytes(SE.replace("PR1PR2 mid", "PR2PR1 mid").encode("ascii"))
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            ref = json.loads(out.getvalue())["reference"]
            self.assertFalse(ref["return_order_match"])
            self.assertEqual(ref["differences"][-1], dict(round=3, observed="123", reference="213"))
            with self.assertRaisesRegex(SystemExit, "different boot"):
                main(["rw", str(rw), "--reference", str(rw)])
            se.write_bytes(rw.read_bytes())
            with self.assertRaisesRegex(SystemExit, "VC FAIL se"):
                main(args)

    def test_equal_priority(self):
        old, new = "PR1PR2 mid", "PR2PR1 mid"
        self.assertEqual(check(SE.replace(old, new), "se")["rounds"][2]["order"], "213")
        with self.assertRaisesRegex(ValueError, "FIFO"):
            check(boot().replace(old, new), "rw")
        # The early worker in round 4 can have any ID on SE.
        old = "PR1XZ term=1 wait=258 code=77PR2 mid=258 code=77PR3"
        for a, b, c in permutations("123"):
            new = f"PR{a}XZ term=1 wait=258 code=77PR{b} mid=258 code=77PR{c}"
            self.assertEqual(check(SE.replace(old, new), "se")["rounds"][3]["order"], a + b + c)
            if new != old:
                with self.assertRaisesRegex(ValueError, "FIFO"):
                    check(boot().replace(old, new), "rw")

    def test_mixed_completion(self):
        for mode, text in (("se", SE), ("rw", boot())):
            before, fourth = text.split("VC r=4 ")
            # A complete three-round boot predates this case.
            with self.assertRaisesRegex(ValueError, "missing or duplicate rounds"):
                check(before + "VC DONE" + fourth.split("VC DONE")[1], mode)
            for old, new in (("PR1XZ", "PR1Z"), ("PR1XZ", "PR1ZX"), ("PR1XZ", "PR1XXZ"),
                             ("PR2 mid", "PR2X mid"), ("PR3", "PR3X"), ("PR2 mid", "PR1 mid"),
                             ("PR2 mid", "mid"), ("wait=258", "wait=0"), ("mid=258", "mid=0"),
                             ("mid=258 code=77", "mid=258 code=259"), ("PR3", "PR2")):
                self.assertIn(old, fourth)
                with self.subTest(mode=mode, old=old, new=new), self.assertRaises(ValueError):
                    check(before + "VC r=4 " + fourth.replace(old, new), mode)

    def test_active_controller(self):
        for mode, text in (("se", SE), ("rw", boot())):
            before, fifth = text.split("VC r=5 ")
            with self.assertRaisesRegex(ValueError, "missing or duplicate rounds"):
                check(before + "VC DONE" + fifth.split("VC DONE")[1], mode)
            for old, new in (("!AZ", "!Z"), ("!AZ", "!ZA"), ("!AZ", "!AAZ"),
                             ("wait=258", "wait=0"), ("PR1", "PR1X"), ("PR1", "PR2")):
                self.assertIn(old, fifth)
                with self.subTest(mode=mode, old=old, new=new), self.assertRaises(ValueError):
                    check(before + "VC r=5 " + fifth.replace(old, new), mode)
        for i in range(1, 5):
            prefix, rest = boot().split(f"VC r={i} ")
            with self.subTest(extra_marker=i), self.assertRaises(ValueError):
                check(prefix + f"VC r={i} " + rest.replace("depth=860", "depth=860 active=1", 1), "rw")
        for old, new in ((" active=1", ""), (" active=1", " active=0"),
                         (" active=1", " active=1 active=1"), (" active=1", "\n active=1"),
                         ("depth=860", "depth=860 active=0")):
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                check(boot().replace(old, new, 1), "rw")

    def test_child_close(self):
        for new in ("Z term=1", "ZC term=1C", "CZ term=1", "Z term=C1"):
            with self.subTest(new=new), self.assertRaises(ValueError):
                check(SE.replace("Z term=1C", new), "se")
        # The first close must belong to the child, with this round's
        # complete counters immediately before it on the instrumented OS.
        with self.assertRaises(ValueError):
            check(boot().replace("XZ\nVCK", "X\nVCK", 1).replace("C term=1", "ZC term=1", 1), "rw")

    def test_interleaving(self):
        for mode, text in (("se", SE), ("rw", boot())):
            for old, new in (("PR1XZ", "PR1Z"), ("PR1XZ", "PR1ZX"), ("W2G2", "G2W2"),
                             ("term=1", "term=0"), ("wait=258", "wait=0"),
                             ("wait=258 code=77", "wait=258 code=259"),
                             ("code=77PR1", "code=77PR1X"), ("PR1PR2", "PPR1R2"),
                             ("PR1PR2", "PR2PR2"), ("PR1PR2", "PR1PR2X"),
                             ("mid=258", "mid=0"), ("mid=258 code=77", "mid=258 code=42"),
                             ("PR3", "PR3X"), ("PR3", "PR2"), ("PR3", ""),
                             ("final=0", "final=258"), ("final=0 code=77", "final=0 code=0"),
                             ("LCU", "LU"), ("LCU", "LC"), ("VC r=3", "VC r=2"),
                             ("VC DONE", "VC FAIL"), ("VC DONE", "VC DONE\nVC DONE")):
                self.assertIn(old, text)
                with self.subTest(mode=mode, old=old, new=new), self.assertRaises(ValueError):
                    check(text.replace(old, new, 1), mode)
            for prefix in ("VC r=2\n", "VCK held=0\n", "panic:\n", "VP DONE\n", "RESULT: FAIL\n"):
                with self.subTest(mode=mode, prefix=prefix), self.assertRaises(ValueError):
                    check(prefix + text, mode)

    def test_kernel(self):
        text = boot()
        for old, new in ((LOAD, ""), ("object 1 at c13b9000", "object 1 at c13b8000"),
                         ("/VCCHILD2", "/VCCHILD1"), (UNLOAD, ""), ("held=0", "held=1"),
                         ("parked=3", "parked=2"), ("resumed=3", "resumed=2"),
                         ("forced=0", "forced=1"), ("forced=1", "forced=0"),
                         ("forced=3", "forced=2"), ("pages=3,3", "pages=3,2"),
                         ("forced=2", "forced=3"), ("forced=2", "forced=1"),
                         ("forced=2 pages=3,3", "forced=2 pages=2,2"),
                         ("depth=860", "depth=0"), ("depth=860", "depth=3776"),
                         ("exits with code 0", "exits with code 1"), ("ALL TESTS DONE", "")):
            self.assertIn(old, text)
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                check(text.replace(old, new, 1), "rw")
