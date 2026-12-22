# SPDX-License-Identifier: GPL-2.0-or-later
"""Posts before and during a VxD wait, nested waits and unrelated interrupts."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "race_check.py"))
check, main = checker["check"], checker["main"]

# Counters as printed by a 20 MiB boot: peak, parked, early, nested, strays
COUNTS = {1: (1, 1, 1, 0, 0), 2: (1, 1, 1, 0, 0), 3: (1, 1, 1, 0, 0), 4: (1, 1, 1, 0, 0),
          5: (1, 1, 1, 0, 0), 6: (2, 2, 0, 0, 36), 7: (2, 1, 1, 0, 0), 8: (2, 1, 1, 0, 0),
          9: (2, 1, 1, 0, 0), 10: (2, 1, 1, 0, 0), 11: (2, 1, 1, 0, 0), 12: (2, 2, 0, 0, 0),
          13: (2, 1, 1, 0, 0), 14: (2, 1, 1, 0, 0), 15: (2, 2, 0, 0, 0), 16: (1, 1, 0, 0, 2),
          17: (2, 2, 0, 3, 1), 18: (1, 1, 64, 0, 0), 19: (1, 2, 0, 0, 0), 20: (1, 2, 0, 0, 0),
          21: (2, 2, 0, 0, 0), 22: (2, 2, 0, 0, 0), 23: (2, 2, 0, 0, 0), 24: (2, 2, 0, 0, 0)}
TAKE = """vpicd: IRQ 4 virtualized, PIC mask b8 0e
vpicd: IRQ 4 physically unmasked, PIC mask a8 0e (was b8 0e)
vpicd: IRQ 3 virtualized, PIC mask a8 0e
vpicd: IRQ 3 physically unmasked, PIC mask a0 0e (was a8 0e)
"""
GIVE = """vpicd: IRQ 4 physically masked, PIC mask b0 0e (was a0 0e)
vpicd: IRQ 4 back to default behaviour
vpicd: IRQ 3 physically masked, PIC mask b8 0e (was b0 0e)
vpicd: IRQ 3 back to default behaviour
"""


def log(mode):
    text = "" if mode == "se" else "vxdldr: RACEVXD  (RACEVXD) loaded, id 0\n"
    for number in range(1, checker["ROUNDS"][mode] + 1):
        peak, parked, early, nested, strays = COUNTS[number]
        trace = checker["TRACE"][number]
        if mode == "se" and number == 16:
            trace = trace.replace("n1R1.", "R1n1.")
        calls = parked + early
        text += f"VR r={number} "
        if mode == "rw":
            text += TAKE
            line = {3: 4, 6: 3}.get(number)
            if line:
                text += "".join(f"vpicd: IRQ {line} from the hardware ({i}), to c13c843d\n" for i in range(1, 5))
            trace += GIVE + (f"\nVRK peak={peak} parked={parked} early={early} posts={calls} held=0 "
                             f"pages={calls},{calls} nested={nested} depth=1157\n")
        text += trace + f" joins={calls} posts={calls} returns={calls} strays={strays}\n"
    if mode == "rw":
        text += "vxdldr: RACEVXD  unloaded\n"
    text += "VR DONE\n"
    if mode == "rw":
        text += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    return text


class VxdRace(unittest.TestCase):
    def test_reference(self):
        with TemporaryDirectory() as tmp:
            rw, ref = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(log("rw").replace("\n", "\r\n").encode("ascii"))
            ref.write_bytes(log("se").replace("\n", "\r\n").encode("ascii"))
            with redirect_stdout(io.StringIO()) as out:
                main(["rw", str(rw), "--reference", str(ref)])
            result = json.loads(out.getvalue())
            self.assertEqual(len(result["rounds"]), 24)
            self.assertEqual(result["differs_from_se"], [16])

    def test_rejects(self):
        good = {mode: log(mode) for mode in ("rw", "se")}
        for mode, old, new in (
                ("rw", "P.W1R1.", "P.W1.R1."),              # an early post did not release the call
                ("rw", "W2.PR2.", "W2R2.P."),               # a second return on one post
                ("rw", "W1...W2.", "W1.R1..W2."),           # an unrelated interrupt completed the call
                ("rw", "W2HPR1.PR2.", "W2HPR2.PR1."),       # the wrong one of two callers
                ("rw", "n3n2n1W2", "n3n1n2W2"),
                ("se", "n3n2R1n1", "n3R1n2n1"),
                ("rw", "posts=65", "posts=66"),
                ("rw", "early=64", "early=63"),
                ("rw", "strays=36", "strays=35"),
                ("rw", "nested=3", "nested=2"),
                ("rw", "held=0", "held=1"),
                ("rw", "pages=65,65", "pages=65,64"),
                ("rw", "depth=1157", "depth=3777"),
                ("rw", "vpicd: IRQ 3 back to default behaviour\n", ""),
                ("rw", "from the hardware (4)", "from the hardware (5)"),
                ("rw", "vxdldr: RACEVXD  unloaded\n", ""),
                ("rw", "VR r=9 ", "VR r=8 "),
                ("rw", "ALL TESTS DONE", "PANIC: VQ invariant 1"),
                ("se", "VR DONE", "VR FAIL line=1")):
            with self.subTest(new=new):
                check(good[mode], mode)
                self.assertIn(old, good[mode])
                with self.assertRaises(ValueError):
                    check(good[mode].replace(old, new, 1), mode)


if __name__ == "__main__":
    unittest.main()
