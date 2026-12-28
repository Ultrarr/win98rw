"""What scripts/test-qemu.sh selects and accepts, with stand-ins for the boots."""
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[2]

# Read by bash before the script (BASH_ENV). The functions are read-only, so
# those of scripts/guest.sh and scripts/runs/ do not replace them. Every boot
# passes; the one that boot() itself sees is the loader's refusal.
STANDINS = r"""
main_run() { echo "BOOT $1"; log=$logs/$1.log rc=1 ok=1 ms=1; : > "$log"; }
boot() { echo 'This build of win98rw needs' > "$4"; return 19; }
wininit_run() { :; }
fm_run() { :; }
serial_run() { [[ -z ${LOSE:-} ]] || summary=; }
restart_run() { :; }
sync_run() { :; }
readonly -f main_run boot wininit_run fm_run serial_run restart_run sync_run
"""


class Selection(unittest.TestCase):
    def run_script(self, cpu, **env):
        with TemporaryDirectory() as folder:
            standins = Path(folder, "standins.sh")
            standins.write_text(STANDINS, encoding="ascii")
            clean = {k: v for k, v in os.environ.items()
                     if k not in ("PROFILES", "REPEAT", "TEST_GROUPS")}
            run = subprocess.run(
                ["bash", str(ROOT / "scripts/test-qemu.sh")], text=True,
                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                env=dict(clean, CPU=cpu, B=folder, LOGS=folder, QEMU="true", BASH_ENV=str(standins),
                         **{"TEST_GROUPS": "main", **env}))
        summary = re.search(r"^SUMMARY: (.*)$", run.stdout, re.M)
        return run.returncode, summary and summary[1].split("  "), run.stdout

    def rejected(self, text, cpu, **env):
        status, summary, output = self.run_script(cpu, **env)
        self.assertEqual(status, 1, output)
        self.assertIsNone(summary, output)      # before the first boot
        self.assertRegex(output, "(?m)^FAIL: .*" + re.escape(text))

    def test_repeated_profile(self):
        status, summary, output = self.run_script("486", PROFILES="486", REPEAT="3")
        self.assertEqual(status, 0, output)
        self.assertIn("486-20m 3/3", summary)
        self.assertIn("wininit-pentium3 1/1", summary)
        self.assertEqual(re.findall("^BOOT (.*)", output, re.M), [f"486-20m-{i}" for i in (1, 2, 3)])

    def test_compatible_profiles(self):
        # the 486 cannot run this build: its refusal has a result of its own
        for profiles in ("486 pentium3", " pentium3\n", ""):
            with self.subTest(profiles=profiles):
                status, summary, output = self.run_script("p2", PROFILES=profiles)
                self.assertEqual(status, 0, output)
                self.assertIn("pentium3-64m 1/1", summary)
                self.assertIn("refuse-pentium-32m 1/1", summary)
                self.assertEqual(re.findall("^BOOT (.*)", output, re.M), ["pentium3-64m"])

    def test_nothing_selected(self):
        self.rejected("no profile bad", "486", PROFILES="bad")
        self.rejected("no profile bad", "486", PROFILES="486 bad")
        self.rejected("no profile 486,pentium3", "486", PROFILES="486,pentium3")
        self.rejected("PROFILES=486 cannot run the p2 build", "p2", PROFILES="486", REPEAT="3")
        self.rejected("no group mian", "486", TEST_GROUPS="mian wininit")

    def test_repeat(self):
        for repeat in ("0", "-1", "x", "1.5", "03"):
            self.rejected(f"REPEAT={repeat} ", "486", PROFILES="486", REPEAT=repeat)

    def test_lost_main_result(self):
        status, summary, output = self.run_script("486", PROFILES="486", LOSE="1")
        self.assertEqual(status, 1, output)
        self.assertIn("wininit-pentium3 1/1", summary)
        self.assertIn("FAIL: no result of the main run on 486-20m", output)

    def test_wininit_alone(self):
        status, summary, output = self.run_script("p2", TEST_GROUPS="wininit", PROFILES="486")
        self.assertEqual(status, 0, output)
        self.assertEqual([x for x in summary if x], ["wininit-pentium3 1/1"])

    def test_main_timeout(self):
        runner = (ROOT / "scripts/runs/main.sh").read_text(encoding="utf-8")
        manual = (ROOT / "docs/BUILD.md").read_text(encoding="utf-8")
        limit = re.search(r'^\s*boot (\d+) "\$cpu" "\$ram" "\$log" -monitor ', runner, re.M)
        self.assertIsNotNone(limit)
        self.assertIn(f"{limit[1]} seconds per boot", manual)

    def test_focused_suites(self):
        """make help, the Focused workflow and docs/BUILD.md name the same suites."""
        text = subprocess.run(["make", "-s", "help"], cwd=ROOT, text=True, check=True,
                              stdout=subprocess.PIPE).stdout
        suites = sorted(re.search(r"make test-NAME +NAME = (.*)", text)[1].split())
        workflow = (ROOT / ".github/workflows/focused.yml").read_text(encoding="utf-8")
        options = re.search(r"options:\n((?: +- .*\n)+)", workflow)[1]
        self.assertEqual(sorted(set(re.findall(r"- (\S+)", options)) - {"main"}), suites)
        rows = re.findall(r"^\| (`test-.*?) \|", (ROOT / "docs/BUILD.md").read_text(encoding="utf-8"), re.M)
        self.assertEqual(sorted(re.findall("`test-(.*?)`", " ".join(rows))), suites)


if __name__ == "__main__":
    unittest.main()
