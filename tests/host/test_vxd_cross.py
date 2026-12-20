# SPDX-License-Identifier: GPL-2.0-or-later
"""Nested calls across close and deferred external process termination."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "cross_check.py"))
check, main = checker["check"], checker["main"]

SE = """VX r=1 OIQq1DWGLCK[NVvn]BARXMJFLCUK exit=1
VX r=2 POI1DWGS!Z term=1 wait=258 code=77TRCU final=0 code=77
VX r=3 OIQqHh1DWGLCK[NVvn]BARXMJFLCKLCUK exit=1
VX DONE
"""
LOAD = ("le: LIFEVXD.VXD: 1 objects, 48 fixups, DDB at c13b9000\n"
        "le:   object 1 at c13b9000, 1200 bytes, flags 2047\n"
        "vxdldr: LIFEVXD  (LIFEVXD) loaded, id 0\n")
UNLOAD = "vxdldr: LIFEVXD  unloaded\n"


def boot():
    handles = ("O" + LOAD + "IQq1DWGLCK[NVvn]BARXMJFL\n"
               "VXK aliases=1 nested=1 external=0\n"
               "VLK irq=0 immediate=1 process=0 close=0 pages=4,4 depth=1100\n"
               "CU" + UNLOAD + "K exit=1\r\n")
    child = ('PCreateProcess: "C:\\VXTEST.EXE" /VXCHILD -> started\n'
             "O" + LOAD + "I1DWGS!Z term=1 wait=258 code=77TR\n"
             "VXK aliases=0 nested=0 external=1\n"
             "VLK irq=0 immediate=0 process=1 close=0 pages=1,1 depth=980\n"
             "CU" + UNLOAD + " final=0 code=77\r\n")
    three = (handles.replace("Qq1D", "QqHh1D").replace("JFL", "JFLCKL")
             .replace("aliases=1", "aliases=2"))
    return ("RESULT: PASS\r\nVX r=1 " + handles + "VX r=2 " + child + "VX r=3 " + three +
            "VX DONE\r\ndpmi: client exits with code 0\nALL TESTS DONE\r\n")


class VxdCross(unittest.TestCase):
    def test_reference(self):
        with TemporaryDirectory() as tmp:
            rw, se = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(boot().encode("ascii"))
            se.write_bytes(SE.encode("ascii"))
            args = ["rw", str(rw), "--reference", str(se)]
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            result = json.loads(out.getvalue())
            self.assertTrue(result["reference"]["exact_order_match"])
            self.assertEqual(result["reference"]["traces"], result["traces"])
            rows = result["rounds"]
            self.assertEqual([r["pages"] for r in rows], [[4, 4], [1, 1], [4, 4]])
            self.assertEqual([r["depth"] for r in rows], [1100, 980, 1100])
            self.assertEqual([r["external"] for r in rows], [0, 1, 0])
            self.assertEqual([r["aliases"] for r in rows], [1, 0, 2])
            self.assertEqual([r["nested"] for r in rows], [1, 0, 1])
            self.assertEqual([rows[1][k] for k in ("wait", "code", "final", "final_code")],
                             [258, 77, 0, 77])
            with self.assertRaisesRegex(SystemExit, "different boot"):
                main(["rw", str(rw), "--reference", str(rw)])
            se.write_bytes(rw.read_bytes())
            with self.assertRaisesRegex(SystemExit, "VX FAIL se"):
                main(args)

    def test_guest(self):
        # A racing SE boot did reach VX DONE, but returned to user
        # code before the parent printed its immediate observations.
        raced = SE.replace("Z term=1 wait=258 code=77TR", "ZTRX term=1 wait=258 code=77")
        with self.assertRaisesRegex(ValueError, "se round 2"):
            check(raced, "se")
        for mode, text in (("se", SE), ("rw", boot())):
            for old, new in (("IQq", "Qq"), ("IQq", "I"), ("IQq", "IQIq"),
                             ("q1D", "q2D"), ("WGLCK", "WGK"), ("LCK", "LCUK"),
                             ("Hh", ""), ("Hh", "HhHh"), ("FLCKL", "FL"), ("FLCKL", "FLCUKL"),
                             ("[NVvn]", "[Nd]"), ("[NVvn]", "[Nn]Vv"), ("Vv", "vV"),
                             ("BARXM", "BRXAM"), ("exit=1", "exit=0"),
                             ("S!Z", "SZ!"), ("term=1", "term=0"), ("wait=258", "wait=0"),
                             ("code=77TR", "code=259TR"), ("TR", "RT"), ("TR", "TRX"),
                             ("final=0", "final=258"), ("final=0 code=77", "final=0 code=42"),
                             ("VX r=3", "VX r=1"), ("VX DONE", "VX FAIL line=1")):
                self.assertIn(old, text)
                with self.subTest(mode=mode, old=old, new=new), self.assertRaises(ValueError):
                    check(text.replace(old, new, 1), mode)

    def test_kernel(self):
        text = boot()
        for old, new in (("aliases=1", "aliases=0"), ("nested=1", "nested=0"),
                         ("aliases=2", "aliases=1"), ("aliases=2 nested=1", "aliases=2 nested=2"),
                         ("FLCKL\nVXK", "FL\nVXK"),
                         ("external=1", "external=0"), ("immediate=1", "immediate=0"),
                         ("process=1", "process=0"), ("close=0", "close=1"), ("irq=0", "irq=4"),
                         ("pages=4,4", "pages=3,3"), ("pages=4,4", "pages=4,3"),
                         ("pages=1,1", "pages=1,0"), ("depth=980", "depth=0"),
                         ("depth=1100", "depth=3776"), ("VXK", "VLK"), ("VLK", "\nVLK"),
                         ("c13b9000", "c13b8000"), ("loaded, id 0", "loaded, id 1"),
                         (LOAD, LOAD * 2), (UNLOAD, ""), (UNLOAD, UNLOAD * 2),
                         ("/VXCHILD", "/VLCHILD"), ("started", "failed"),
                         ("code 0", "code 1"), ("ALL TESTS DONE", "")):
            self.assertIn(old, text)
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                check(text.replace(old, new, 1), "rw")

    def test_mixed_or_incomplete(self):
        for mode, text in (("se", SE), ("rw", boot())):
            for bad in (text * 2, "PANIC: early\n" + text, "watchdog: stuck\n" + text,
                        "VL DONE\n" + text, "VXK\n" + text, text.split("VX DONE")[0],
                        SE if mode == "rw" else boot()):
                with self.assertRaises(ValueError):
                    check(bad, mode)


if __name__ == "__main__":
    unittest.main()
