# SPDX-License-Identifier: GPL-2.0-or-later
"""Signal, UART and last-close paths in one isolated LIFEVXD boot."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "life_check.py"))
check, main = checker["check"], checker["main"]

SE = """VL r=1 ODWGBARXMJFLCUK exit=1
VL r=2 ODWGBAMRXJFLCUK exit=1
VL r=3 ODWGHRXJFLCUK exit=1 irq=0
VL r=4 ODWGHRXJFLCUK exit=1 irq=0
VL r=5 ODWGSLCUKTRXJ exit=1
VL r=6 PODWGSETRC child=42
VL r=7 ODWGBARXMJFLCK exit=1
VL DONE
"""


def boot(retry=False):
    load = ("le: LIFEVXD.VXD: 1 objects, 48 fixups, DDB at c13b9000\n"
            "le:   object 1 at c13b9000, 1200 bytes, flags 2047\n"
            "vxdldr: LIFEVXD  (LIFEVXD) loaded, id 0\n")
    unload = "vxdldr: LIFEVXD  unloaded\n"
    events = ("BARXMJFL", "BAMRXJFL", "HRXJFL", "HRXJFL", "SLCUKTR", "SETR", "BARXMJFL")
    text = "RESULT: PASS\r\n"
    for i, body in enumerate(events, 1):
        pages = 2 if i in (1, 2, 7) else 1
        irq = {3: 4, 4: 3}.get(i, 0)
        child = 'PCreateProcess: "C:\\VLTEST.EXE" /VLCHILD -> started\n' if i == 6 else ""
        text += f"VL r={i} " + child + "O" + (load if i <= 5 or retry else "") + "DWG"
        if irq:
            unmasked = "a8" if irq == 4 else "b0"
            body = (f"vpicd: IRQ {irq} virtualized, PIC mask b8 0e\n"
                    f"vpicd: IRQ {irq} physically unmasked, PIC mask {unmasked} 0e (was b8 0e)\n"
                    f"vpicd: IRQ {irq} from the hardware (1), to c13b9234\n"
                    f"HRXJFvpicd: IRQ {irq} physically masked, PIC mask b8 0e (was {unmasked} 0e)\n"
                    f"vpicd: IRQ {irq} back to default behaviour\nL")
        text += (body + f"\nVLK irq={irq} immediate={int(i in (1, 7))} process={int(i == 6)} "
                 f"close={int(i == 5)} pages={pages},{pages} depth=1052\n")
        if i < 5 or retry:
            text += ("U" if i == 5 else "CU") + unload
        elif i > 5:
            text += "C"
        text += {5: "XJ exit=1", 6: " child=42"}.get(i, "K exit=1")
        text += (" irq=0" if irq else "") + "\r\n"
    return text + "VL DONE\r\ndpmi: client exits with code 0\nALL TESTS DONE\r\n"


def residency_pair(retry=False):
    rw = boot(retry).replace("loaded, id 0\nD", "loaded, id 0\nI1D")
    rw = rw.replace("\nODWG", "\nO2DWG").replace("7 ODWG", "7 O3DWG")
    se = SE.replace("OD", "OI1D", 5).replace("POD", "PO2D").replace("7 OD", "7 O3D")
    return rw, se


class VxdLife(unittest.TestCase):
    def test_residency_reference(self):
        rw, se = residency_pair()
        observed = check(se, "se", residency=True)["rounds"]
        self.assertEqual([r["session"] for r in observed], [1, 1, 1, 1, 1, 2, 3])
        self.assertEqual([r["init"] for r in observed], [True] * 5 + [False] * 2)
        with TemporaryDirectory() as tmp:
            log, ref = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            log.write_bytes(rw.encode("ascii"))
            ref.write_bytes(se.encode("ascii"))
            args = ["rw", str(log), "--reference", str(ref), "--residency"]
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            result = json.loads(out.getvalue())
            self.assertTrue(result["reference"]["exact_order_match"])
            self.assertEqual([r["session"] for r in result["rounds"]], [1, 1, 1, 1, 1, 2, 3])
            log.write_bytes(residency_pair(True)[0].encode("ascii"))
            with redirect_stdout(io.StringIO()) as out:
                main(args + ["--retry-unload"])
            result = json.loads(out.getvalue())
            self.assertTrue(all(r["init"] and r["session"] == 1 for r in result["rounds"]))
            self.assertEqual(result["reference"]["traces"][5], "PO2DWGSETRC")
            self.assertEqual([r["round"] for r in result["reference"]["differences"]], [5, 6, 7])
            log.write_bytes(rw.encode("ascii"))
            ref.write_bytes(SE.encode("ascii"))
            with self.assertRaisesRegex(SystemExit, "VL FAIL se"):
                main(args)

    def test_residency_rejects_mixed_images(self):
        rw, se = residency_pair()
        for mode, tagged, plain in (("rw", rw, boot()), ("se", se, SE)):
            with self.assertRaises(ValueError):
                check(tagged, mode)
            with self.assertRaises(ValueError):
                check(plain, mode, residency=True)
            self.assertNotIn("session", check(plain, mode)["rounds"][0])
            for new in ("D", "1D", "II1D", "I2D", "I1ID", "I01D"):
                with self.subTest(mode=mode, new=new), self.assertRaises(ValueError):
                    check(tagged.replace("I1D", new, 1), mode, residency=True)
        for old, new in (("O2D", "OI1D"), ("O2D", "OI2D"), ("O3D", "O2D"), ("O3D", "OI3D")):
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                check(se.replace(old, new), "se", residency=True)
        with self.assertRaises(ValueError):
            check(rw.replace("\nI1D", "\n2D"), "rw", residency=True)

    def test_reference(self):
        with TemporaryDirectory() as tmp:
            rw, se = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(boot().encode("ascii"))
            se.write_bytes(SE.encode("ascii"))
            args = ["rw", str(rw), "--reference", str(se)]
            with redirect_stdout(io.StringIO()) as out:
                main(args)
            result = json.loads(out.getvalue())
            self.assertEqual(result["rounds"][2]["irq"], 4)
            self.assertEqual(result["rounds"][4]["close"], 1)
            self.assertEqual(result["rounds"][5]["child"], 42)
            self.assertTrue(result["reference"]["exact_order_match"])
            self.assertEqual(result["reference"]["differences"], [])
            rw.write_bytes(boot(True).replace("BARXM", "BRXAM").encode("ascii"))
            with redirect_stdout(io.StringIO()) as out:
                main(args + ["--preemptible", "--retry-unload"])
            ref = json.loads(out.getvalue())["reference"]
            self.assertEqual([r["round"] for r in ref["differences"]], [1, 5, 6, 7])
            rw.write_bytes(boot().encode("ascii"))
            with self.assertRaisesRegex(SystemExit, "different boot"):
                main(["rw", str(rw), "--reference", str(rw)])
            se.write_bytes(rw.read_bytes())
            with self.assertRaisesRegex(SystemExit, "VL FAIL se"):
                main(args)

    def test_signal_and_fallback(self):
        alternate = boot().replace("BARXM", "BRXAM")
        self.assertEqual(check(boot(), "rw")["traces"][0], check(SE, "se")["traces"][0])
        for text, mode, preempt in ((alternate, "rw", False), (boot(), "rw", True), (SE, "se", True)):
            with self.assertRaises(ValueError):
                check(text, mode, preempt)
        fallback = SE.replace("HRX", "BARXM").replace(" irq=0", " irq=50")
        self.assertEqual(check(fallback, "se")["rounds"][2]["irq_error"], 50)
        for bad in (fallback.replace("irq=50", "irq=0"), SE.replace("irq=0", "irq=50")):
            with self.assertRaises(ValueError):
                check(bad, "se")

    def test_broken_kernel(self):
        text = boot()
        for before, after in (("BARXM", "BAMRX"), ("BAMRX", "BRXAM"),
                              ("SLCUKTR", "SLKTR"), ("SETR", "SETXR"),
                              ("CUvxdldr", "UCvxdldr"), ("close=1", "close=0"),
                              ("immediate=1", "immediate=0"), ("process=1", "process=0"),
                              ("pages=2,2", "pages=1,1"), ("pages=1,1", "pages=1,0"),
                              ("depth=1052", "depth=0"), ("depth=1052", "depth=4096"),
                              ("irq=4", "irq=3"), ("IRQ 4 from", "IRQ 3 from"),
                              ("IRQ 3 back", "IRQ 4 back"), ("HRXJF", "RXJF"),
                              ("mask a8", "mask b8"), ("was b0", "was b8"),
                              ("c13b9234", "c13b94b0"), ("c13b9234", "c13b8fff"),
                              ("c13b9000", "c13b8000"), ("loaded, id 0", "loaded, id 1"),
                              ("unloaded", "unloading"), ("VLK", "noise\nVLK"),
                              ("/VLCHILD", "/WRONG"), ("started", "failed"),
                              ("code 0", "code 1"), ("ALL TESTS DONE", "")):
            self.assertIn(before, text)
            with self.subTest(before=before), self.assertRaises(ValueError):
                check(text.replace(before, after, 1), "rw")

    def test_close_refusal_and_retry(self):
        text = boot(True)
        unload = "vxdldr: LIFEVXD  unloaded\n"
        early = text.replace("\nU" + unload, "\nU").replace("SLCUK", "SLCU" + unload + "K")
        with self.assertRaises(ValueError):
            check(early, "rw", retry_unload=True)
        for before, after in (("SLCUKTR", "SLCKTR"), ("SLCUKTR", "SLCUUKTR"),
                              ("SLCUKTR", "SLCU" + unload + "KTR"),
                              ("\nU" + unload, "\n" + unload),
                              ("\nU" + unload, "\nCU" + unload),
                              ("\nU" + unload, "\nU" + unload * 2)):
            self.assertIn(before, text)
            with self.subTest(change=after), self.assertRaises(ValueError):
                check(text.replace(before, after, 1), "rw", retry_unload=True)

    def test_resident_image(self):
        with self.assertRaisesRegex(ValueError, "requires rw"):
            check(SE, "se", retry_unload=True)
        for retry in (False, True):
            with self.subTest(retry=retry), self.assertRaises(ValueError):
                check(boot(not retry), "rw", retry_unload=retry)
        log = boot()
        load = log.split("VL r=1 O", 1)[1].split("DWG", 1)[0]
        for before, after in (("\nODWG", "\nO" + load + "DWG"),
                              ("7 OD", "7 O" + load + "D"),
                              ("SLCUKTR", "SLCKTR"), ("\nXJ", "\nUXJ"),
                              ("\nC child=", "\nCU child="), ("\nCK exit=", "\nCUK exit=")):
            self.assertIn(before, log)
            with self.subTest(change=after), self.assertRaises(ValueError):
                check(log.replace(before, after), "rw")

    def test_incomplete_or_mixed_boot(self):
        for mode, text in (("se", SE), ("rw", boot())):
            for before, after in (("child=42", "child=0"), ("exit=1", "exit=0"),
                                  ("DWG", "DGW"), ("VL r=4", "VL r=3"),
                                  ("VL DONE", "VL FAIL line=1"), ("VL DONE", "VB DONE")):
                self.assertIn(before, text)
                with self.subTest(mode=mode, before=before), self.assertRaises(ValueError):
                    check(text.replace(before, after, 1), mode)
            for bad in (text * 2, "PANIC: early\n" + text, "watchdog: stuck\n" + text,
                        text.split("VL DONE")[0], SE if mode == "rw" else boot()):
                with self.assertRaises(ValueError):
                    check(bad, mode)


if __name__ == "__main__":
    unittest.main()
