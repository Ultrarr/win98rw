"""Desktop comparisons must reject partial or mismatched 486 runs."""
from contextlib import redirect_stderr, redirect_stdout
from copy import deepcopy
from io import StringIO
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/bench"))
import series
import bench
sys.path.pop(0)


class DesktopSeries(unittest.TestCase):
    def setUp(self):
        self.fixed = json.loads(series.FIXED.read_text(encoding="utf-8"))
        self.pairs = [(deepcopy(self.fixed), deepcopy(self.fixed)) for _ in range(3)]

    def test_median_and_worst(self):
        for (_, run), delay, free in zip(self.pairs, (2700, 2730, 3300), (15000, 14000, 14500)):
            run["profiles"][series.PROFILE].update(boot_ms=delay, free_kb=free)
        out = series.compare(self.pairs, self.fixed, self.fixed)
        self.assertEqual(out["profiles"][series.PROFILE]["boot_ms"], 2730)
        self.assertEqual(out["worst"]["free_kb"], 14000)
        self.assertEqual(out["worst"]["boot_ms"], 3300)
        self.assertFalse(any(out["regressions"].values()))

    def invoke(self, main, *args, error=None):
        with redirect_stderr(StringIO()) as stderr, redirect_stdout(StringIO()):
            if error is None:
                self.assertEqual(main(list(map(str, args))), 0)
            else:
                with self.assertRaises(SystemExit) as exc:
                    main(list(map(str, args)))
                self.assertEqual(exc.exception.code, 2)
                self.assertIn(error, stderr.getvalue())

    def test_local_reference(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            files = [root / f"sample{i}.json" for i in range(6)]
            run = {k: self.fixed[k] for k in ("system", "cpu", "dlls", "commit", "profiles")}
            run["qemu"] = "local QEMU"
            for path, delay in zip(files, (2720, 2700, 2700, 2710, 2710, 2720)):
                run["profiles"][series.PROFILE]["boot_ms"] = delay
                path.write_text(json.dumps(run), encoding="utf-8")
            local = root / "local.json"
            self.invoke(series.main, "--capture", *files[:2], "--out", local, error="RUN RUN RUN")
            self.invoke(series.main, "--capture", *files[:2], files[0], "--out", local,
                        error="repeated input")
            capture = ["--capture", *files[:3], "--out", local]
            self.invoke(series.main, *capture)
            saved = json.loads(local.read_text(encoding="utf-8"))
            self.assertEqual(saved["profiles"][series.PROFILE]["boot_ms"], 2700)
            self.assertEqual(saved["worst"]["boot_ms"], 2720)
            pairs = [arg for a, b in zip(files[:3], files[3:]) for arg in ("--pair", a, b)]
            self.invoke(series.main, *pairs, "--prev", local, error="different qemu")
            self.invoke(series.main, *pairs, "--prev", local, "--fixed", local)
            self.invoke(series.main, "--pair", local, *pairs[2:], "--prev", local,
                        "--fixed", local, error="individual run")
            self.invoke(series.main, *pairs, "--prev", local, "--fixed", local, "--out", local,
                        error="overwrite an input")
            self.invoke(series.main, *capture, error="local.json")
            self.assertEqual(json.loads(local.read_text(encoding="utf-8")), saved)

    def test_bench_preserves_inputs(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            previous = root / "results.json"
            previous.write_text("{}", encoding="utf-8")
            args = ["--out", root, "486-20m:5:20:unused"]
            for option in ("--prev", "--baseline"):
                self.invoke(bench.main, *args, option, previous, error="overwrite")
                self.invoke(bench.main, *args, option, root / "missing.json", error="missing.json")
            self.assertEqual(previous.read_text(encoding="utf-8"), "{}")

    def test_strict_previous_profile(self):
        bench.check_previous(self.fixed, self.fixed)
        for change in (dict(qemu="other"), dict(system="win98"), dict(cpu="p2"), dict(profiles={})):
            with self.assertRaises(ValueError):
                bench.check_previous(self.fixed, dict(self.fixed, **change))
        for change in (dict(incomplete=True), dict(hung=["boot_ms"]), dict(icount_shift=4),
                       dict(ram_mb=32), dict(boot_ms=None), dict(idle_cpu_pct=float("nan"))):
            bad = deepcopy(self.fixed)
            bad["profiles"][series.PROFILE].update(change)
            with self.assertRaises(ValueError):
                bench.check_previous(self.fixed, bad)

    def test_done_without_all_measurements(self):
        with TemporaryDirectory() as folder, redirect_stdout(StringIO()) as output:
            root = Path(folder)
            (root / "W98RW.SYS").write_bytes(b"")
            log = root / "partial.log"
            log.write_text("PROBE start_ms=400 boot_us=2700000 tsc=1\nPROBE done\n", encoding="ascii")
            with patch.dict(bench.os.environ, GITHUB_SHA="ce08798"), \
                    patch.object(bench.os, "popen", return_value=StringIO("test QEMU\n")):
                status = bench.main(["--strict", "--build", folder, "--out", folder,
                                     f"486-20m:5:20:{log}"])
            self.assertEqual(status, 1)
            self.assertIn("file_write_ms", output.getvalue())
            report = json.loads((root / "results.json").read_text(encoding="utf-8"))
            self.assertTrue(report["profiles"][series.PROFILE]["incomplete"])

    def test_three_references(self):
        parent = deepcopy(self.fixed)
        parent["profiles"][series.PROFILE]["boot_ms"] = 3100
        for control, run in self.pairs:
            control["profiles"][series.PROFILE]["idle_cpu_pct"] = 0.1
            run["profiles"][series.PROFILE].update(boot_ms=3000, idle_cpu_pct=1.3)
        flags = series.compare(self.pairs, self.fixed, parent)["regressions"]
        self.assertEqual(flags, dict(fixed=["boot_ms"], parent=[], control=["boot_ms", "idle_cpu_pct"]))

    def test_individual_warnings_do_not_move_the_median(self):
        se = json.loads(series.WIN98.read_text(encoding="utf-8"))
        a, b = self.pairs[1]
        a["profiles"][series.PROFILE]["boot_ms"] = 3200
        b["profiles"][series.PROFILE].update(boot_ms=3100, file_write_ms=10.7, free_kb=2000)
        warnings = list(series.observations(self.pairs, self.fixed, self.fixed, se))
        self.assertEqual(warnings, [
            dict(pair=2, role="control", review=dict(fixed=["boot_ms"], parent=["boot_ms"])),
            dict(pair=2, role="candidate", review=dict(fixed=["boot_ms"], parent=["boot_ms"],
                                                       win98=["free_kb", "file_write_ms"]))])
        self.assertFalse(any(series.compare(self.pairs, self.fixed, self.fixed)["regressions"].values()))

    def test_paired_and_reference_checks(self):
        se = deepcopy(self.fixed)
        with self.assertRaises(ValueError):
            list(series.observations(self.pairs, self.fixed, self.fixed, se))
        se["system"] = "win98"
        self.pairs[2][0]["profiles"][series.PROFILE]["boot_ms"] = 2400
        self.assertEqual(list(series.observations(self.pairs, self.fixed, self.fixed, se)),
                         [dict(pair=3, role="candidate", review=dict(paired=["boot_ms"]))])
        se["profiles"][series.PROFILE]["ram_mb"] = 32
        with self.assertRaises(ValueError):
            list(series.observations(self.pairs, self.fixed, self.fixed, se))

    def test_bad_input(self):
        for change in (dict(incomplete=True), dict(hung=["boot_ms"]), dict(file_read_ms=None),
                       dict(ram_mb=32), dict(icount_shift=4), dict(ui_post_us=float("nan"))):
            bad = deepcopy(self.fixed)
            bad["profiles"][series.PROFILE].update(change)
            with self.assertRaises(ValueError):
                series.profile(bad, self.fixed)
        with self.assertRaises(ValueError):
            series.compare(self.pairs[:2], self.fixed, self.fixed)
        for change in (dict(commit="other"), dict(cpu="586"), dict(qemu="other"), dict(dlls=[])):
            pairs = deepcopy(self.pairs)
            pairs[1][0].update(change)
            with self.assertRaises(ValueError):
                series.compare(pairs, self.fixed, self.fixed)
