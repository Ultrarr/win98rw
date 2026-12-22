# SPDX-License-Identifier: GPL-2.0-or-later
"""Caller state after a VxD wait, faults in parked calls and the cost of a stack."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import re
import runpy
from tempfile import TemporaryDirectory
import unittest


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"
checker = runpy.run_path(str(LAB / "owner_check.py"))
check, main = checker["check"], checker["main"]

# One 20 MiB boot. <...> stands for the kernel's own longer lines.
BOOT = """VO r=0
<load OWNRVXD>

VOF call=1 early=1 kernel=1 held=0 pending=0
<fault>
VO c=0 id=1 op=1 exc=c0000005 at=0 data=0 ctx=0
<fault>
VO here exc=c0000005 at=0 ctx=0

VCK held=0 parked=0 resumed=0 forced=0 pages=1,1 depth=872 faults=1
<unload OWNRVXD>
VO r=1
<load OWNRVXD>
<run /VOC11>
aW1aG1aW2aG2<load OWNRVXB>
<run /VOC12>
bW1bG1bW2bG2aPaR1bPbR1bPbR2aPaR2VO c=1 id=1 op=0 err=0 got=40 mask=0 in=4050e0 cr3=235000 fl=0,0 data=0 ctx=0
VO c=1 id=2 op=0 err=0 got=40 mask=0 in=40517c cr3=235000 fl=0,0 data=0 ctx=0

VCK held=0 parked=2 resumed=2 forced=0 pages=2,2 depth=1180 faults=0 peers=1 waiting=0
<unload OWNRVXD>
VO exit=29
VO c=2 id=1 op=0 err=0 got=40 mask=0 in=4050e0 cr3=235000 fl=0,0 data=0 ctx=0
VO c=2 id=2 op=0 err=0 got=40 mask=0 in=40517c cr3=235000 fl=0,0 data=0 ctx=0

VCK held=0 parked=2 resumed=2 forced=0 pages=2,2 depth=1180 faults=0
<unload OWNRVXB>
VO exit=2a
VO r=2
<load OWNRVXD>
<run /VOC21>
aW1aG1aW2aG2
VOF call=3 early=1 kernel=1 held=2 pending=0
<fault>
<fault>
VO here exc=c0000005 at=0 ctx=0
aPaPaR1
VOF call=1 early=0 kernel=1 held=1 pending=1
<fault>
aR2VO c=1 id=1 op=2 exc=c0000005 at=0 data=0 ctx=0
VO c=1 id=2 op=0 err=0 got=40 mask=0 in=40517c cr3=235000 fl=0,0 data=0 ctx=0
VO c=1 id=3 op=1 exc=c0000005 at=0 data=0 ctx=0

VCK held=0 parked=2 resumed=2 forced=0 pages=3,3 depth=1180 faults=2
<unload OWNRVXD>
VO exit=29
VO r=3
<load OWNRVXD>
<run /VOC31>
aW1aG1aW2aG2aPaR1
VOF call=1 early=0 kernel=0 held=1 pending=0
<fault>
aPaR2VO c=1 id=1 op=3 exc=c0000005 at=0 data=0 ctx=0
VO c=1 id=2 op=0 err=0 got=40 mask=0 in=40517c cr3=235000 fl=0,0 data=0 ctx=0

VCK held=0 parked=2 resumed=2 forced=0 pages=2,2 depth=1180 faults=1
<unload OWNRVXD>
VO exit=29
VO r=4
<load OWNRVXD>
<run /VOC41>
aW1aG1aW2aG2aW3aG3aPaPaPaR1
VOF call=1 early=0 kernel=1 held=2 pending=2
aR2aR3
VOF call=3 early=0 kernel=0 held=0 pending=0

VCK held=0 parked=3 resumed=3 forced=3 pages=3,3 depth=1180 faults=2
<unload OWNRVXD>
VO exit=4d
VO DONE
dpmi: client exits with code 0
ALL TESTS DONE
"""
FULL = {
    "load": (r"le: \1.VXD: 1 objects, 18 fixups, DDB at c13c8000\n"
             r"le:   object 1 at c13c8000, 1124 bytes, flags 2047\n"
             r"vxdldr: \1  (\1) loaded, id 0"),
    "unload": r"vxdldr: \1  unloaded",
    "run": r"CreateProcess: C:\\VOTEST.EXE \1 -> started",
}


def full(text):
    for key, line in FULL.items():
        text = re.sub(rf"<{key} (\S+)>", line, text)
    text = text.replace("<fault>", "dpmi: bad client memory at 00720000 (written by the host at "
                                   "c0187915, for the client at 3b:000007f2)")
    return "RESULT: PASS\n" + text


def se():
    text = BOOT[BOOT.index("VO r=1"):BOOT.index("VO r=2")]
    text = re.sub(r"\n?(<.*>|VCK .*)\n", lambda m: "\n" if m[0][0] == "\n" else "", text)
    text = re.sub(r"(?<=[WGPR][12])\n(?=[ab]W)", "", text)
    return text.replace("fl=0,0", "fl=200,0") + "VO DONE\n"


class VxdOwner(unittest.TestCase):
    def test_reference(self):
        with TemporaryDirectory() as tmp:
            rw, ref = Path(tmp) / "rw.log", Path(tmp) / "se.log"
            rw.write_bytes(full(BOOT).replace("\n", "\r\n").encode("ascii"))
            ref.write_bytes(se().replace("\n", "\r\n").encode("ascii"))
            with redirect_stdout(io.StringIO()) as out:
                main(["rw", str(rw), "--reference", str(ref)])
            result = json.loads(out.getvalue())
            self.assertEqual([row["round"] for row in result["rounds"]], [0, 1, 2, 3, 4])
            self.assertEqual([row["exceptions"] for row in result["rounds"]], [2, 0, 3, 1, 0])
            self.assertEqual(result["rounds"][1]["depth"], 1180)
            self.assertEqual(result["reference"], "exact order match")
            other = se().replace("bPbR1bPbR2aPaR2", "aPaR2bPbR1bPbR2")
            ref.write_text(other, "ascii")
            with self.assertRaisesRegex(SystemExit, "VO FAIL se round 1"):
                main(["rw", str(rw), "--reference", str(ref)])

    def test_control(self):
        first = BOOT[:BOOT.index("VO r=1")]
        first = re.sub(r"\nV(OF|CK) .*\n", "\n", first)
        first += "VO DONE\ndpmi: client exits with code 0\nALL TESTS DONE\n"
        self.assertEqual(check(full(first), "control")["rounds"][0]["exceptions"], 2)
        with self.assertRaises(ValueError):
            check(full(first), "rw")

    def test_rejects(self):
        good = full(BOOT)
        check(good, "rw")
        for old, new in (("mask=0", "mask=20"),             # another VM after the wait
                         ("mask=0", "mask=80"),             # DIOCParams changed
                         ("ctx=0", "ctx=4"),                # x87 state
                         ("data=0", "data=2"),              # the reply went elsewhere
                         ("c=2 id=1 op=0 err=0 got=40 mask=0 in=4050e0",
                          "c=2 id=1 op=0 err=0 got=40 mask=0 in=4060e0"),
                         ("at=0", "at=4"),
                         ("exc=c0000005", "exc=c0000094"),
                         ("held=2 pending=0", "held=1 pending=0"),
                         ("pending=1", "pending=0"),        # the other token was lost
                         ("pages=3,3", "pages=3,2"),        # the faulted call kept its stack
                         ("held=0 parked=3", "held=1 parked=3"),
                         ("faults=2", "faults=1"),
                         ("depth=1180", "depth=3777"),
                         ("aPaPaR1\n", "aPaPaR2\n"),
                         ("VO exit=4d", "VO exit=29"),
                         ("vxdldr: OWNRVXB  unloaded\n", ""),
                         ("VO DONE", "VO FAIL line=1"),
                         ("ALL TESTS DONE", "panic: page fault"),
                         ("RESULT: PASS", "RESULT: FAIL")):
            with self.subTest(new=new):
                self.assertIn(old, good)
                with self.assertRaises(ValueError):
                    check(good.replace(old, new, 1), "rw")


def cost_log(mode):
    names, rounds = ("ABCDEFG", 7) if mode.startswith("policy") else ("ABC", 9)
    count = len(names)
    log = ""
    if not mode.endswith("control"):
        each = 1 + rounds * 128
        log += "V14 cost " + " ".join(f"{k}={each}" for k in names) + f" balanced={each * count}\n"
    if mode == "policy":
        log += "V14 policy idle=1 scan=23,43 top=5088 free=3995\n"
    log += (f"DIOCTEST: V14 QPC=1193182 block=128 warm={count} calls={count * rounds * 128}\n")
    for r in range(1, rounds + 1):
        log += f"DIOCTEST: V14 round={r} " + " ".join(f"{k}={8000 + 100 * i}" for i, k in enumerate(names)) + "\n"
    return log


class VxdStackCost(unittest.TestCase):
    def test_modes(self):
        bench = runpy.run_path(str(LAB / "bench.py"))["check"]
        end = "DIOCTEST: PASS\ndpmi: client exits with code 0\nALL TESTS DONE\n"
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "guest.log"
            for mode in ("control", "cost", "policy-control", "policy"):
                with self.subTest(mode=mode):
                    path.write_text(cost_log(mode) + end, "ascii")
                    with redirect_stdout(io.StringIO()) as out:
                        bench(mode, path)
                    result = json.loads(out.getvalue())
                    self.assertEqual(result["differences"]["B-A"]["ticks"],
                                     [100] * result["paired_rounds"])
                    self.assertEqual("kept_pages_idle" in result, mode == "policy")
            path.write_text(cost_log("policy").replace("idle=1", "idle=2") + end, "ascii")
            with self.assertRaisesRegex(SystemExit, "kept stack"):
                bench("policy", path)


if __name__ == "__main__":
    unittest.main()
