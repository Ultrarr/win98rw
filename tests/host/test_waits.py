"""Check that a partial 486 run cannot pass as a latency sample."""
from contextlib import redirect_stderr, redirect_stdout
import importlib.util
import io
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("waits", ROOT / "tools/bench/waits.py")
waits = importlib.util.module_from_spec(spec)
spec.loader.exec_module(waits)


class WaitLogs(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.log = Path(tmp.name) / "guest.log"

    def wait_data(self):
        rows = ["WAITPROBE start"]
        for key, n in waits.WAITS.items():
            if key == "hold":
                rows.append("WAITPROBE memory before_kb=40 loaded_min_kb=36 after_kb=40")
            rows.append(f"WAITPROBE {key} ms=50 units={n} peer=0 gap_ms=50 ticks=2 late_ms=40")
        rows += ["WAITPROBE contender ms=101", "WAITPROBE done"]
        return "\n".join(rows)

    def test_comparisons(self):
        self.log.write_text(self.wait_data())
        second = self.log.with_name("second.log")
        second.write_text(self.wait_data())
        output = self.log.with_name("result.json")

        def run(*args):
            stdout = io.StringIO()
            with patch("sys.argv", ["waits.py", "wait-slow", str(self.log), *map(str, args)]), \
                    redirect_stdout(stdout), redirect_stderr(io.StringIO()):
                waits.main()
            return stdout.getvalue()

        run("--out", output)
        ref = output.read_bytes()
        summary = run("--fixed", output, "--prev", output, "--control", output)
        self.assertIn("control median", summary)
        self.assertIn("paired delta", summary)
        total, = (s for s in summary.splitlines() if s.startswith("write_and_flush.ms"))
        self.assertEqual(total.split()[1:], ["100"] * 6 + ["0"])
        self.assertNotIn("write_and_flush.ms", json.loads(ref)["wait-slow"])
        for args in [(self.log,), (second, "--control", output), ("--out", self.log),
                     ("--prev", output, "--out", output)]:
            with self.assertRaises(SystemExit) as err:
                run(*args)
            self.assertEqual(err.exception.code, 2)
        self.assertEqual(output.read_bytes(), ref)
        self.assertEqual(self.log.read_text(), self.wait_data())

    def test_one_run_under_two_names(self):
        self.log.write_text(self.wait_data())
        alias = self.log.with_name("alias.log")
        try:
            os.link(self.log, alias)
        except OSError as err:
            self.skipTest(f"no hard links in temporary directory: {err}")
        for args in ([str(alias)], ["--out", str(alias)]):
            argv = ["waits.py", "wait-slow", str(self.log), *args]
            with patch("sys.argv", argv), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as err:
                waits.main()
            self.assertEqual(err.exception.code, 2)
            self.assertEqual(self.log.read_text(), self.wait_data())

    def test_paired_totals(self):
        # Independent medians would give 7 + 3. The median per-boot sum is 12.
        rows = {"large.ms": [5, 7, 10], "flush_large.ms": [7, 3, 2]}
        self.assertEqual(waits.displayed(rows)["write_and_flush.ms"], [12, 10, 12])
        self.assertEqual(waits.displayed({"READ.ms": [17]}), {"READ.ms": [17]})

    def test_wait(self):
        data = self.wait_data()
        self.log.write_text(data)
        self.assertEqual(waits.samples([self.log], "WAITPROBE")["large.gap_ms"], [50])
        with self.assertRaises(ValueError):
            waits.parse(self.log, "WAITPROBE", cold=True)
        displaced = data.replace("WAITPROBE ini", "WAITPROBE displaced bytes=2097152\nWAITPROBE ini")
        self.log.write_text(displaced)
        self.assertEqual(waits.parse(self.log, "WAITPROBE", cold=True)["ini.ms"], 50)
        with self.assertRaises(ValueError):
            waits.parse(self.log, "WAITPROBE")
        for bad in (data.replace("units=100", "units=1"), data.replace("done", "FAIL"),
                    data.partition("\n")[2], data.replace("start", "start\nWAITPROBE other"),
                    data + "\nWAITPROBE done", data + "\nwatchdog: stopped",
                    data + "\nWAITPROBE start2", data.replace("ms=50 ", "ms=-1 "),
                    data.replace("peer=0", "peer=0 peer=2")):
            self.log.write_text(bad)
            with self.assertRaises(ValueError):
                waits.parse(self.log, "WAITPROBE")

    def test_separate_clocks(self):
        data = self.wait_data().replace("WAITPROBE ini", "WAITPROBE displaced bytes=2097152\nWAITPROBE ini")
        clock = "WAITCLOCK tsc_per_ms=2700000\n"
        dual = clock + data.replace("late_ms=40", "late_ms=40 ticks_ms=29")
        self.log.write_text(dual)
        parsed = waits.parse(self.log, "WAITPROBE", cold=True, dual=True)
        self.assertEqual(parsed["large.ms"], 50)
        self.assertEqual(parsed["large.ticks_ms"], 29)
        self.assertEqual(parsed["tsc_per_ms"], 2700000)
        with self.assertRaises(ValueError):
            waits.parse(self.log, "WAITPROBE", cold=True)
        for bad in (data, dual.replace("2700000", "0"), clock + dual,
                    dual.replace(" ticks_ms=29", "", 1), dual.replace(clock, "")):
            self.log.write_text(bad)
            with self.assertRaises(ValueError):
                waits.parse(self.log, "WAITPROBE", cold=True, dual=True)

    def test_reference(self):
        current = {"large.ms": [15, 16], "large.peer": [12, 18]}
        self.log.write_text(json.dumps({"wait-slow": current}))
        self.assertEqual(waits.reference(self.log, "wait-slow", current), current)
        for bad in ([], [1], [1, True], [None, 3], [-1, 10], "12"):
            old = {**current, "large.ms": bad}
            self.log.write_text(json.dumps({"wait-slow": old}))
            with self.assertRaises(ValueError):
                waits.reference(self.log, "wait-slow", current)
        with self.assertRaises(ValueError):
            waits.reference(self.log, "wait-slow", {"large.ms": [17]})

    def test_zero_reference_calibration(self):
        current = {"tsc_per_ms": [2700000]}
        self.log.write_text(json.dumps({"wait-cold-tsc": {"tsc_per_ms": [0]}}))
        with self.assertRaisesRegex(ValueError, "calibration"):
            waits.reference(self.log, "wait-cold-tsc", current)

    def test_memory(self):
        rows = ["MEMCHECK idle total_kb=20352 free_kb=15480"]
        for i in range(11):
            kind = "cycle" if i else "warmup"
            rows.append(f"MEMCHECK {kind} index={i} samples=12 ready_kb=15100 "
                        f"min_kb={15000 - i} after_kb={15480 - i}")
        rows += ["MEMCHECK summary warm_kb=15480 min_kb=14990 after_kb=15470 retained_kb=10",
                 "MEMCHECK done"]
        data = "\n".join(rows)
        self.log.write_text(data)
        result = waits.parse(self.log, "MEMCHECK")
        self.assertEqual(result["summary.retained_kb"], 10)
        self.assertEqual(result["cycle.10.min_kb"], 14990)
        for bad in (data.replace("retained_kb=10", "retained_kb=0"),
                    data.replace("index=2 ", "index=1 "), data.replace("samples=12", "samples=2"),
                    data.replace("20352", "32768"), data.replace(rows[5], ""), data + "\nMEMCHECK FAIL"):
            self.log.write_text(bad)
            with self.assertRaises(ValueError):
                waits.parse(self.log, "MEMCHECK")

    def test_disk(self):
        rows = ["DISKBG BASE rounds_per_100ms=3741 tsc_per_ms=999977", "DISKBG WRITE ms=15",
                "DISKBG BG" + " 101" * 16 + " total_pct=101", "DISKBG FLUSH ms=1",
                "DISKBG READ bytes=4194304 ms=4096 kb_per_s=1000"]
        for key in waits.READS:
            api, chunk = key.split(".")
            rows.append(f"DISKBG RDBG chunk={chunk} bytes=2097152 ms=2048 "
                        f"cpu_pct=20 tick_late_max_ms=100 ticks=10 api={api}")
        rows.append("DISKBG done")
        self.log.write_text("\n".join(rows))
        self.assertEqual(waits.parse(self.log, "DISKBG")["ReadFile.4096.cpu_pct"], 20)
        second = self.log.with_name("second.log")
        second.write_text(self.log.read_text().replace("3741", "788").replace("999977", "999978"))
        output = self.log.with_name("disk.json")
        argv = ["waits.py", "disk-on", str(self.log), str(second), "--out", str(output)]
        with patch("sys.argv", argv), redirect_stdout(io.StringIO()):
            waits.main()
        report = json.loads(output.read_text())
        self.assertEqual(report["disk-on-calibration"],
                         {"rounds_per_100ms": [3741, 788], "tsc_per_ms": [999977, 999978]})
        metrics = waits.samples([self.log, second], "DISKBG")
        self.assertNotIn("BASE.rounds_per_100ms", metrics)
        self.assertEqual(waits.reference(output, "disk-on", metrics), metrics)
        for bad in (rows[:-1], rows[1:], rows[:5] + rows[6:], rows + [rows[5]],
                    rows[:2] + [rows[2].replace(" 101", "", 1)] + rows[3:],
                    rows[:2] + [rows[3], rows[2]] + rows[4:],
                    [rows[0].replace("999977", "0")] + rows[1:]):
            self.log.write_text("\n".join(bad))
            with self.assertRaises(ValueError):
                waits.parse(self.log, "DISKBG")

    def test_profile(self):
        header = "BENCHCFG cpu=486,tsc=on ram=20 bps=1048576 icount=5 diskwait=off\n"
        self.log.write_text(header)
        waits.check_profile([self.log], "disk-icount-off")
        for case in ("disk-off", "disk-icount-on", "wait-fast", "memory"):
            with self.assertRaises(ValueError):
                waits.check_profile([self.log], case)
        other = self.log.with_name("other.log")
        for content in ("", header * 2, header + "DISKCLOCK BASE\n", header.replace("20", "32")):
            other.write_text(content)
            with self.assertRaises(ValueError):
                waits.check_profile([self.log, other], "disk-icount-off")

    def test_trace_logs_are_only_for_diagnostics(self):
        other = self.log.with_name("traced.log")
        for header in ("", "BENCHCFG cpu=486,tsc=on ram=20 bps=1048576 icount=off diskwait=on\n"):
            self.log.write_text(header + self.wait_data())
            for tag in ("DISKCLOCK", "KFSWAIT", "KFLUSH", "LOADTRACE", "KSEG", "SLICED", "BPH", "BH7"):
                other.write_text(header + tag + " sample\n" + self.wait_data())
                with self.assertRaisesRegex(ValueError, "instrumented"):
                    waits.check_profile([self.log, other], "wait-slow")
                self.assertEqual(waits.parse(other, "WAITPROBE")["large.ms"], 50)
