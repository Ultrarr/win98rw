"""Regression tests for the GitHub Actions summary. No emulation required."""

from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from scripts.ci_summary import report


class SummaryTest(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.logs = Path(tmp.name)
        self.console = self.logs / "console.txt"

    def summary(self, suite=""):
        return "\n".join(report(self.logs, self.console, suite, "486", "sound", "failure"))

    def test_native_driver_and_check(self):
        self.console.write_text("PASS ac97-486-20m\nFAIL native-486-20m (qemu exit 1)\n")
        folder = self.logs / "test-sound-native"
        folder.mkdir()
        (folder / "native-486-20m.log").write_bytes(
            b"DSTEST: FAIL 58: a 3D buffer plays\r\r\nALL TESTS DONE\r\n")
        text = self.summary()
        for part in ("1 passed, 1 failed", "W16SND.DRV", "DSTEST #58", "DirectSound",
                     "tests/dstest.c", "make test-sound-native CPU=486 PROFILES=486"):
            self.assertIn(part, text)

    def test_missing_marker_without_failure_line(self):
        self.console.write_text("Missing: GUITEST: EDIT: PASS\nFAIL user32-edit (QEMU exit 124)\n")
        text = self.summary("user32-edit")
        self.assertIn("Missing: GUITEST: EDIT: PASS", text)
        self.assertIn("make test-user32-edit CPU=486", text)

    def test_fat_boot_logs_and_profiles(self):
        for profile, group in (("486", "system"), ("pentium", "main"), ("pentium3", "system")):
            with self.subTest(profile=profile):
                run = "fatfsd-" + profile
                self.console.write_text(f"FAIL {run}\n")
                (self.logs / f"{run}-write.log").write_text("FATDOS: CREATED\n")
                (self.logs / f"{run}-read.log").write_text("FATW32: FAIL read contents\n")
                text = self.summary()
                self.assertIn(f"{run}-write.log", text)
                self.assertIn(f"{run}-read.log", text)
                self.assertEqual(text.count("tests/fatw32.c"), 1)
                self.assertIn("read contents", text)
                self.assertIn(f"make test CPU=486 TEST_GROUPS={group} PROFILES={profile}", text)

    def test_loader_refusal_counts_as_a_pass(self):
        self.console.write_text("PASS refuse-486-20m: the loader refuses the 486\n")
        self.assertIn("1 passed, 0 failed", self.summary())

    def test_wine_counts_only_regressions(self):
        wine = self.logs / "winetest.log"
        wine.write_text("WINETEST: DDRAW_T.EXE ddraw1\n"
                        "  ddraw1.c:42: Test failed: known failure\n"
                        "WINETEST: ddraw:ddraw1: crash (list: crash): same\n"
                        "WINETEST: USER32_T.EXE edit\n"
                        + "  edit.c:740: Test failed: unexpected dialog code\n" * 200
                        + "WINETEST: user32:edit: timeout (list: crash): WORSE\n"
                        "WINETEST: FAIL: 1 of 2 tests\n")
        text = self.summary()
        self.assertNotIn("known failure", text)
        self.assertIn("user32:edit: timeout", text)
        self.assertEqual(text.count("edit.c:740"), 1)
        self.assertIn("200x", text)
        self.assertIn("make winetest", text)

    def test_no_guest_log(self):
        self.console.write_text("module.c:5: error: missing declaration\n")
        self.assertIn("module.c:5: error", self.summary())

    def test_expected_failures(self):
        self.console.write_text("PASS restart-panic-pentium3\n")
        (self.logs / "winetest.log").write_text(
            "WINETEST: user32:edit: crash (list: crash): same\nWINETEST: PASS (1 tests)\n")
        text = self.summary()
        self.assertNotIn("make winetest", text)
        self.assertIn("1 same", text)
        self.assertIn("1 passed, 0 failed", text)
