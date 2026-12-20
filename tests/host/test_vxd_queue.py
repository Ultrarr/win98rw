# SPDX-License-Identifier: GPL-2.0-or-later
"""Queue order, stack accounting and forty concurrent waits on isolated boots."""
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


def boot(rw, orders=("123", "231", "312"), final_levels="10,8,6", pages=8, depth=None):
    data = "VQ VERSION=C0000A04\r\n"
    if rw:
        data += "vxdldr: QUEUEVXD (QUEUEVXD) loaded, id 0\n"
    for i, phase in enumerate(("NNN signal=NNN", "LHN signal=LHN", "LHN signal=NLH")):
        order = orders[i]
        data += f"VQ r={i+1} enter={phase} W1G1W2G2W3G3" + "".join("PR" + x for x in order)
        if rw:
            levels = ("8,8,8", "10,8,6", final_levels)[i]
            measured = "" if depth is None else f" depth={depth}"
            data += (f"\nVQK peak=3 parked=3 resumed=3 held=0 pages={3*pages},{3*pages} "
                     f"picks={order} prio={levels}{measured}\n")
        data += f" joined=123 returned={order} gates=3 signals=3 returns=3 timeouts=0\r\n"
    if rw:
        data += "vxdldr: QUEUEVXD unloaded\n"
    data += "VQ DONE\r\n"
    if rw:
        data += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    return data


def scale_boot(pages=1, depth=1200):
    data = "vxdldr: SCALEVXD (SCALEVXD) loaded, id 0\n"
    ids = list(range(1, 41))
    for number, rejected in ((1, 1), (2, 0)):
        if number == 2:
            ids.sort(key=lambda i: (i - 1) % 3, reverse=True)
        data += (f"VQK peak=40 parked=40 resumed=40 held=0 pages={40*pages},{40*pages} "
                 f"rejected={rejected} depth={depth}\n"
                 f"VQS r={number} joined=40 gates=40 rejected={rejected} posts=40 returns=40 "
                 f"order={','.join(map(str, ids))}\r\n")
    return data + ("vxdldr: SCALEVXD unloaded\nVQS DONE\r\n"
                   "dpmi: client exits with code 0\nALL TESTS DONE\r\n")


class VxdQueue(unittest.TestCase):
    def test_pages_cli(self):
        with TemporaryDirectory() as tmp:
            log = Path(tmp) / "guest.log"
            for mode, sample in (("rw", boot(True, pages=2, depth=1056)), ("scale", scale_boot(2, 1056))):
                log.write_bytes(sample.encode("ascii"))
                with redirect_stdout(io.StringIO()) as out:
                    main([mode, str(log), "--pages-per-stack", "2"])
                self.assertEqual(json.loads(out.getvalue())["rounds"][0]["depth"], 1056)
                with self.assertRaisesRegex(SystemExit, "wrong stack size"):
                    main([mode, str(log), "--pages-per-stack", "1"])
            with self.assertRaisesRegex(SystemExit, "no SE reference"):
                main(["scale", str(log), "--pages-per-stack", "2", "--reference", str(log)])

    def test_stack_bounds(self):
        for pages in (1, 2, 8):
            limit = pages * 4096 - 320
            for mode, build, count in (("rw", lambda p, d: boot(True, pages=p, depth=d), 3),
                                       ("scale", scale_boot, 40)):
                with self.subTest(mode=mode, pages=pages):
                    row = check(build(pages, limit), mode, pages)["rounds"][0]
                    self.assertEqual(row["pages"], [pages * count] * 2)
                    self.assertEqual(row["depth"], limit)
                    for bad in (0, limit + 1):
                        with self.assertRaises(ValueError):
                            check(build(pages, bad), mode, pages)

    def test_legacy_and_mixed_sizes(self):
        self.assertNotIn("depth", check(boot(True), "rw")["rounds"][0])
        with self.assertRaisesRegex(ValueError, "missing stack depth"):
            check(boot(True), "rw", 8)
        with self.assertRaises(ValueError):
            check(boot(False), "se", 8)
        log = boot(True, depth=900)
        self.assertEqual(check(log, "rw")["rounds"][0]["depth"], 900)
        for bad in (boot(True, pages=1), boot(True, pages=2), boot(True, pages=3, depth=111),
                    log.replace(" depth=900", "", 1), log.replace("24,24", "6,6", 1),
                    log.replace("24,24", "6,3"), log.replace("24,24", "7,7")):
            with self.assertRaises(ValueError):
                check(bad, "rw")

    def test_scale_records(self):
        log = scale_boot()
        first, second = check(log, "scale", 1)["rounds"]
        self.assertEqual((first["rejected"], second["rejected"]), (1, 0))
        self.assertEqual(first["order"], list(range(1, 41)))
        self.assertEqual(second["order"][12:15], [39, 2, 5])
        with self.assertRaisesRegex(ValueError, "requires --pages-per-stack"):
            check(log, "scale")
        for before, after in (("peak=40", "peak=39"), ("parked=40", "parked=41"),
                              ("resumed=40", "resumed=39"), ("held=0", "held=1"),
                              ("40,40", "40,39"), ("depth=1200", ""),
                              ("rejected=1 depth", "rejected=0 depth"),
                              ("rejected=0 posts", "rejected=1 posts"),
                              ("joined=40", "joined=39"), ("gates=40", "gates=41"),
                              ("posts=40", "posts=39"), ("returns=40", "returns=41"),
                              ("order=1,2", "order=2,1"), ("order=3,6", "order=6,3"),
                              ("39,2,5", "2,39,5"), ("37,40", "37,37"), ("37,40", "37"),
                              ("r=2", "r=1"), ("\nVQS r=2", "\n\nVQS r=2"),
                              ("SCALEVXD", "QUEUEVXD"), ("unloaded", "loaded"),
                              ("VQS DONE", "VQS FAIL line=123\nVQS DONE"),
                              ("VQS DONE", "VQ DONE"), ("code 0", "code 1"),
                              ("ALL TESTS DONE", "")):
            self.assertIn(before, log)
            with self.subTest(before=before), self.assertRaises(ValueError):
                check(log.replace(before, after, 1), "scale", 1)
        for bad in (log + log, boot(True) + log, log + "PANIC: exception"):
            with self.assertRaises(ValueError):
                check(bad, "scale", 1)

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
