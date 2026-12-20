# SPDX-License-Identifier: GPL-2.0-or-later
"""Three independently observed waiter orders, one disposable boot per log."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "queue_check.py"))
check, main = checker["check"], checker["main"]


def boot(rw, orders=("123", "231", "312"), final_levels="10,8,6"):
    data = "VQ VERSION=C0000A04\r\n"
    if rw:
        data += "vxdldr: QUEUEVXD (QUEUEVXD) loaded, id 0\n"
    for i, phase in enumerate(("NNN signal=NNN", "LHN signal=LHN", "LHN signal=NLH")):
        order = orders[i]
        data += f"VQ r={i+1} enter={phase} W1G1W2G2W3G3" + "".join("PR" + x for x in order)
        if rw:
            levels = ("8,8,8", "10,8,6", final_levels)[i]
            data += ("\nVQK peak=3 parked=3 resumed=3 held=0 pages=24,24 "
                     f"picks={order} prio={levels}\n")
        data += f" joined=123 returned={order} gates=3 signals=3 returns=3 timeouts=0\r\n"
    if rw:
        data += "vxdldr: QUEUEVXD unloaded\n"
    data += "VQ DONE\r\n"
    if rw:
        data += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    return data


class VxdQueue(unittest.TestCase):
    def test_reference_cli(self):
        with TemporaryDirectory() as tmp:
            rw, se = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(boot(True).encode("ascii"))
            se.write_bytes(boot(False).encode("ascii"))
            args = ["rw", str(rw), "--reference", str(se)]
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            result = json.loads(out.getvalue())
            self.assertEqual(result["orders"], ["123", "231", "312"])
            self.assertTrue(result["reference"]["match"])
            self.assertEqual(result["rounds"][2]["prio"], [10, 8, 6])
            # Even an equal-priority difference must fail exact comparison.
            se.write_bytes(boot(False, ("321", "231", "312")).encode("ascii"))
            with self.assertRaisesRegex(SystemExit, "differ from SE"):
                main(args)
            with self.assertRaisesRegex(SystemExit, "different boot"):
                main(["se", str(se), "--reference", str(se)])
            # Both systems report the same GetVersion. A second rw log
            # with matching orders must not stand in for a reference.
            se.write_bytes(rw.read_bytes())
            with self.assertRaisesRegex(SystemExit, "VQ FAIL se"):
                main(args)

    def test_se_observes_without_assuming_policy(self):
        orders = ["312", "123", "213"]
        self.assertEqual(check(boot(False, orders), "se")["orders"], orders)
        self.assertEqual(check(boot(True, ("321", "231", "312")), "rw")["orders"][0], "321")

    def test_duplicate_waiter_even_when_all_reports_agree(self):
        for rw in (False, True):
            with self.subTest(rw=rw), self.assertRaisesRegex(ValueError, "waiter IDs"):
                check(boot(rw, ("112", "231", "312")), "rw" if rw else "se")

    def test_bad_guest(self):
        for rw in (False, True):
            mode = "rw" if rw else "se"
            log = boot(rw)
            for before, after in (("C0000A04", "C0000004"), ("W2G2", "W2T"), ("PR1PR2", "PPR1R2"),
                                  ("returned=123", "returned=132"), ("joined=123", "joined=321"),
                                  ("r=2", "r=3"), ("signal=NLH", "signal=LHN"),
                                  ("gates=3", "gates=2"), ("signals=3", "signals=2"),
                                  ("returns=3", "returns=2"), ("timeouts=0", "timeouts=1"),
                                  ("PR2PR3", "PR2R3"), ("VQ DONE", "VQ DONE\nwatchdog: stalled"),
                                  ("VQ DONE", "VQ FAIL"), ("VQ DONE", "VQ DONE\nPANIC: fault")):
                self.assertIn(before, log)
                with self.subTest(mode=mode, before=before), self.assertRaises(ValueError):
                    check(log.replace(before, after, 1), mode)
            for bad in (log + log, boot(not rw), log.split("VQ DONE")[0]):
                with self.assertRaises(ValueError):
                    check(bad, mode)

    def test_bad_kernel(self):
        for before, after in (("peak=3", "peak=1"), ("parked=3", "parked=2"),
                              ("resumed=3", "resumed=2"), ("held=0", "held=1"),
                              ("24,24", "24,16"), ("picks=231", "picks=321"),
                              ("10,8,6", "10,8,7"), ("code 0", "code 1"),
                              ("loaded, id 0", "loaded, id 1"), ("unloaded", "loaded"),
                              ("ALL TESTS DONE", ""), ("24,24", "16,16"),
                              ("\nVQK", "\nnoise\nVQK")):
            self.assertIn(before, boot(True))
            with self.subTest(before=before), self.assertRaises(ValueError):
                check(boot(True).replace(before, after, 1), "rw")
        # Each cleanup record belongs to one specific round.
        line = next(row for row in boot(True).splitlines() if row.startswith("VQK"))
        for replacement in ("", line + "\n" + line):
            with self.subTest(replacement=replacement), self.assertRaises(ValueError):
                check(boot(True).replace(line, replacement), "rw")
        # Third round now really picked the old first choice, even though
        # the actual priorities printed at each selection are accurate.
        bad = boot(True, ("123", "231", "231"), final_levels="6,10,8")
        with self.assertRaisesRegex(ValueError, "higher priority bypassed"):
            check(bad, "rw")


if __name__ == "__main__":
    unittest.main()
