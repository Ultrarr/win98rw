# SPDX-License-Identifier: GPL-2.0-or-later
"""Disk waits, shared owners and late or missing posts at process exit."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "tail_check.py"))
check, main = checker["check"], checker["main"]
LOAD = """le: TAILVXD.VXD: 1 objects, 18 fixups, DDB at c07d1000
le:   object 1 at c07d1000, 564 bytes, flags 2047
vxdldr: TAILVXD  (TAILVXD) loaded, id 0
"""


def kernel_lines(number, trace):
    if number != 12:
        trace = trace.replace("OI", "O" + LOAD + "I", 1)
    if number < 10:
        trace = trace.replace("UK", "Uvxdldr: TAILVXD  unloaded\nK")
    trace = trace.replace("Y", 'YCreateProcess: "C:\\VTTEST.EXE" /VTb0 -> started\n')
    reuse = "\nVTR reused=1 busy=1\n" if number == 3 else ""
    counters = "".join(
        "\nVTK parked={parked} resumed={resumed} early={early} forced={forced} pages={allocated},{released} "
        "depth=1052 active={active} io={io} freed={freed} self={self} owners={owners} waiting={waiting}\n"
        .format(**{**call, "freed": int(number == 3)}) for call in checker["KERNEL"][number])
    return trace + reuse + counters


def log(mode, lost=False):
    text = ""
    for number in [11, 12][:1 + (mode == "rw")] if lost else range(1, 11):
        trace = checker["TRACES"][number] + ("31500" if number == 11 else "")
        text += f"VT r={number} " + (kernel_lines(number, trace) if mode == "rw" else trace) + "\n"
        if number == 11:
            text += "VT HELD\n"
            if mode == "rw":
                text += "dpmi: client exits with code 0\n\nVTE abandoned=1 pages=1\n"
    if not lost:
        text += "VT DONE\n"
    if mode == "rw":
        text += ("VT AGAIN DONE\n" if lost else "") + "dpmi: client exits with code 0\nALL TESTS DONE\n"
    return text


class VxdTail(unittest.TestCase):
    def test_reference(self):
        for lost, rounds in (False, 10), (True, 2):
            with self.subTest(lost=lost), TemporaryDirectory() as tmp:
                rw, ref = Path(tmp) / "rw.log", Path(tmp) / "se.log"
                rw.write_bytes(log("rw", lost).replace("\n", "\r\n").encode("ascii"))
                ref.write_bytes(log("se", lost).replace("\n", "\r\n").encode("ascii"))
                with redirect_stdout(io.StringIO()) as out:
                    main(["rw", str(rw), "--reference", str(ref)] + ["--lost"] * lost)
                result = json.loads(out.getvalue())
                self.assertEqual(len(result["rounds"]), rounds)
                self.assertTrue(result["matches_se"])

    def test_slot_coverage(self):
        """A boot in which paging hid the reused slot passes and says so."""
        text = log("rw")
        self.assertTrue(check(text, "rw")["rounds"][2]["reused_busy"])
        text = text.replace("\nVTR reused=1 busy=1\n", "")
        self.assertFalse(check(text, "rw")["rounds"][2]["reused_busy"])
        text = text.replace("freed=1", "freed=0")
        self.assertEqual(check(text, "rw")["rounds"][2]["freed_waiting"], 0)

    def test_rejects(self):
        good = {(mode, lost): log(mode, lost) for mode in ("rw", "se") for lost in (False, True)}
        for mode, lost, old, new in (
                ("rw", False, "held=258 code=77", "held=0 code=77"),        # gone before its call returned
                ("rw", False, "beat=0", "beat=1"),                          # the stopped reader went on
                ("rw", False, "fresh=1", "fresh=0"),
                ("rw", False, "P1R2C", "P1R1C"),                            # the wrong owner
                ("rw", False, "P0R2X2C", "P0R1C"),                          # not the higher priority
                ("rw", False, "CKOT0R1C", "CUKOT0R1C"),                     # unloaded with a call and a timer
                ("rw", False, "E wait=258", "E wait=0"),
                ("rw", False, "orphan=258", "orphan=0"),
                ("rw", False, "io=1 freed=0", "io=0 freed=0"),              # the controller was not at the disk
                ("rw", False, "self=1", "self=0"),
                ("rw", False, "pages=1,1", "pages=1,0"),
                ("rw", False, "forced=0", "forced=1"),
                ("rw", False, "early=1", "early=0"),
                ("rw", False, "freed=1", "freed=0"),                        # reuse without a freed slot
                ("rw", False, "depth=1052", "depth=3777"),
                ("rw", False, "owners=1 waiting=1", "owners=0 waiting=0"),
                ("rw", False, "vxdldr: TAILVXD  unloaded\n", ""),
                ("rw", False, "VT r=9 ", "VT r=8 "),
                ("rw", False, "ALL TESTS DONE", "PANIC: VQ invariant 1"),
                ("rw", True, "abandoned=1", "abandoned=0"),
                ("rw", True, "VT AGAIN DONE\n", ""),
                ("se", True, "ms=31500", "ms=31499"),
                ("se", True, "late=258", "late=0"),
                ("se", False, "VT DONE", "VT FAIL line=1")):
            with self.subTest(new=new):
                text = good[mode, lost]
                check(text, mode, lost)
                self.assertIn(old, text)
                with self.assertRaises(ValueError):
                    check(text.replace(old, new, 1), mode, lost)


if __name__ == "__main__":
    unittest.main()
