# SPDX-License-Identifier: GPL-2.0-or-later
"""Driver and kernel traces for the one-page BURSTVXD lab."""
from contextlib import redirect_stderr, redirect_stdout
import io
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "burst_check.py"))
check, main = checker["check"], checker["main"]


def boot(rw, orders=("231", "231", "231", "231")):
    text = "vxdldr: BURSTVXD (BURSTVXD) loaded, id 0\n" if rw else ""
    for i, order in enumerate(orders, 1):
        n = len(order)
        flags = int(i == 2)
        text += f"VB r={i} W1G1W2G2W3G3"
        if i == 3:
            text += (f" term=1 wait=258 code=77 PPR{order[0]}R{order[1]}"
                     f" mid=0 victim=0 first=258 PR{order[2]}")
        else:
            text += ("NT" if flags else "") + "PPP" + "".join("R" + x for x in order)
        if rw:
            text += (f"\nVBK peak=3 parked=3 posts={n} irq={3*flags} resumed={n} "
                     f"cancelled={int(i == 3)} held=0 pages=3,3 depth=1016\n")
        text += f" joined=3 gates=3 posts={n} returns={n} order={order} noise={flags} timers={flags}"
        text += (" mask=5 final=0 code=77" if i == 3 else "") + "\r\n"
    if rw:
        text += "vxdldr: BURSTVXD unloaded\n"
    text += "VB DONE\r\n"
    if rw:
        text += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    return text


class VxdBurst(unittest.TestCase):
    def test_rounds(self):
        result = check(boot(True), "rw")
        self.assertEqual(result["orders"], ["231", "231", "231", "231"])
        self.assertEqual([r["irq"] for r in result["rounds"]], [0, 3, 0, 0])
        self.assertEqual(result["rounds"][2]["cancelled"], 1)
        self.assertEqual(result["rounds"][2]["resumed"], 3)
        self.assertEqual(result["rounds"][2]["mask"], 5)
        self.assertEqual(result["rounds"][2]["pages"], [3, 3])
        self.assertEqual(result["rounds"][3]["depth"], 1016)

    def test_se_observation_and_identity(self):
        orders = ["312", "132", "321", "123"]
        self.assertEqual(check(boot(False, orders), "se")["orders"], orders)
        with self.assertRaisesRegex(ValueError, "priority order"):
            check(boot(True, orders), "rw")
        for third in ("221", "331", "132", "213"):
            with self.subTest(order=third), self.assertRaises(ValueError):
                check(boot(False, ("213", "132", third, "123")), "se")
        with self.assertRaisesRegex(ValueError, "waiter IDs"):
            check(boot(False, ("223", "132", "231", "123")), "se")

    def test_bad_guest(self):
        for rw in (True, False):
            log, mode = boot(rw), "rw" if rw else "se"
            for old, new in (("r=4", "r=1"), ("G2W3", "W3G2"), ("PPPR2", "PPR2P"),
                             ("NTPPP", "TNPPP"), ("NTPPP", "NTPP"), ("NT", "T"),
                             ("R3R1", "R1R3"), ("order=231 ", "order=132 "),
                             ("term=1", "term=0"), ("wait=258", "wait=0"), ("code=77", "code=0"),
                             ("mid=0", "mid=258"), ("victim=0", "victim=258"),
                             ("first=258", "first=0"), ("258 PR1", "258 R1P"),
                             ("mask=5", "mask=7"), ("final=0", "final=258"),
                             ("final=0 code=77", "final=0 code=2"),
                             ("noise=1", "noise=0"), ("timers=1", "timers=2"),
                             ("joined=3", "joined=2"), ("gates=3", "gates=2"),
                             ("posts=3 returns=3", "posts=2 returns=3"), ("returns=3", "returns=2"),
                             ("VB DONE", "VB FAIL line=54")):
                self.assertIn(old, log)
                with self.subTest(mode=mode, old=old), self.assertRaises(ValueError):
                    check(log.replace(old, new, 1), mode)
            for bad in (log + log, log + "panic: fault", log + "WATCHDOG: ended",
                        log + "VQ DONE\n", log.split("VB r=4")[0], boot(not rw)):
                with self.assertRaises(ValueError):
                    check(bad, mode)

    def test_bad_kernel(self):
        log = boot(True)
        for old, new in (("peak=3", "peak=2"), ("parked=3", "parked=4"),
                         ("posts=3 irq=3", "posts=2 irq=3"), ("irq=3", "irq=0"),
                         ("irq=0", "irq=3"), ("cancelled=1", "cancelled=0"),
                         ("resumed=3 cancelled=1", "resumed=2 cancelled=1"), ("held=0", "held=1"),
                         ("pages=3,3", "pages=3,2"), ("pages=3,3", "pages=6,6"),
                         ("depth=1016", "depth=0"), ("depth=1016", "depth=3776"),
                         ("\nVBK", "\nextra\nVBK"), ("loaded, id 0", "loaded, id 1"),
                         ("unloaded", "loaded"), ("code 0", "code 1"), ("ALL TESTS DONE", "")):
            self.assertIn(old, log)
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                check(log.replace(old, new, 1), "rw")

    def test_reference_cli(self):
        with TemporaryDirectory() as tmp:
            rw, se = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(boot(True).encode("ascii"))
            se.write_bytes(boot(False).encode("ascii"))
            args = ["rw", str(rw), "--reference", str(se)]
            with redirect_stdout(io.StringIO()) as out:
                main(args + ["--exact-order"])
            ref = json.loads(out.getvalue())["reference"]
            self.assertTrue(ref["exact_order_match"])
            self.assertEqual(ref["differences"], [])
            with self.assertRaisesRegex(SystemExit, "different boot"):
                main(["se", str(se), "--reference", str(se)])
            se.write_bytes(rw.read_bytes())
            with self.assertRaisesRegex(SystemExit, "VB FAIL se"):
                main(args)

    def test_reference_permutations(self):
        with TemporaryDirectory() as tmp:
            rw, se = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(boot(True).encode("ascii"))
            args = ["rw", str(rw), "--reference", str(se)]
            orders = ["213", "231", "321", "231"]
            observed = boot(False, orders)
            se.write_bytes(observed.encode("ascii"))
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            ref = json.loads(out.getvalue())["reference"]
            self.assertEqual(ref["orders"], orders)
            self.assertFalse(ref["exact_order_match"])
            self.assertEqual(ref["differences"], [
                dict(round=1, observed="231", reference="213"),
                dict(round=3, observed="231", reference="321"),
            ])
            with self.assertRaisesRegex(SystemExit, "differ from SE"):
                main(args + ["--exact-order"])
            for field in ("mask=5", "first=258", "wait=258", "victim=0"):
                se.write_bytes(observed.replace(field, "bad").encode("ascii"))
                with self.subTest(field=field), self.assertRaisesRegex(SystemExit, "VB FAIL se round 3"):
                    main(args)
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                main(["rw", str(rw), "--exact-order"])


if __name__ == "__main__":
    unittest.main()
