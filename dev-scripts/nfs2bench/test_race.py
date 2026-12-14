"""Regression tests for the log reader, with no game files required."""
from dataclasses import replace
import unittest

from race import measure, read_log


def fixture():
    for i in range(1, 152):
        ms = 1000 * i
        # The first ten samples are a 16-bit menu. Its Lock count is high
        # enough to exercise the depth check when finding the race.
        pitch, bpp = (1280, 16) if i <= 10 else (640, 8)
        yield f"{ms} 3 0 {i * 20} {i * 20}"
        yield f"COST {ms} 1000000 20 400 200 50000 0 0 0 0 0 {pitch} 640 480 f0000000 1 {bpp}"


class RaceTest(unittest.TestCase):
    def test_windows(self):
        samples = read_log(fixture())
        first = measure(samples, 12)
        self.assertIn("23000..83000 ms", first)
        self.assertIn("1200 / 60.000 s = 20.000/s", first)
        self.assertIn("30.0 ticks (0.0600%)", first)
        self.assertIn("91000..151000 ms", measure(samples, 80))

    def test_without_tsc(self):
        samples = [replace(s, ticks=0, lock_ticks=0, unlock_ticks=0, held=0)
                   for s in read_log(fixture())]
        self.assertNotIn("ticks", measure(samples, 12))

    def test_primary_gaps(self):
        # Twenty updates. Check the 2^16 boundary, the denominator for
        # each bucket and the exclusion of the first sample's own costs.
        lines = [line + " 19 65535 1 65536 0 0 0 0 400" if line.startswith("COST") else line
                 for line in fixture()]
        samples = read_log(lines)
        samples[22] = replace(samples[22], gaps=(0,) * 9)
        first = measure(samples, 12)
        self.assertIn("Unlock wrapper 20.0  until next Lock 6553.6", first)
        self.assertIn("1140 gaps, 3276.8 ticks/update", first)
        self.assertIn("60 gaps, 3276.8 ticks/update", first)
        self.assertIn(">=2^22 ticks: 0 gaps", first)
        self.assertNotIn("wrapper", measure(read_log(fixture()), 12))
        for bad in (" 19 1 0 0 0 0 0 0 1", " 20 1 0 0 0 0 0 1 1",
                    " 19 1 1 65535 0 0 0 0 1", " 19 1 1 1048576 0 0 0 0 1", "", " 1"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                changed = lines.copy()
                changed[101] = " ".join(changed[101].split()[:18]) + bad
                measure(read_log(changed), 12)

    def test_long_gaps(self):
        lines = [line.replace(" 1000000 ", " 20000000 ") + " 18 0 0 0 1 1048576 1 4194304 500"
                 if line.startswith("COST") else line for line in fixture()]
        samples = read_log(lines)
        result = measure(samples, 80)
        self.assertIn("60 gaps, 52428.8 ticks/update", result)
        self.assertIn("60 gaps, 209715.2 ticks/update", result)
        with self.assertRaisesRegex(ValueError, "unmatched gaps"):
            measure([replace(s, ticks=0, lock_ticks=0, unlock_ticks=0, held=0)
                     for s in samples], 80)

    def test_client_samples(self):
        prefix = " 19 1000 0 0 0 0 1 4500000 500"
        suffix = " 0 127 10 1 5 0 1 0 1 1 0"
        lines = [line.replace(" 1000000 ", " 5000000 ") + prefix + suffix
                 if line.startswith("COST") else line for line in fixture()]
        # A long delay during the intro can overflow the timer queue.
        # The next report drains it. Neither race window includes that row.
        lines[3] = lines[3].replace(suffix, " 8 127 0 0 0 0 0 0 0 0 0")
        samples = read_log(lines)
        first = measure(samples, 12)
        self.assertIn("540 of 600 callbacks", first)
        self.assertIn("game: 300 (55.556%)", first)
        self.assertIn("WINMM: 60 (11.111%)", first)
        self.assertIn("DDRAW: 60 (11.111%)", first)
        self.assertIn("other: 60 (11.111%)", first)
        for bad in (" 8 127 0 0 0 0 0 0 0 0 0", " 0 126 10 0 1 0 0 0 0 0 0",
                    " 0 127 4 2 3 0 0 0 0 0 0", " 0 127 1025 0 1 0 0 0 0 0 0",
                    " 0 127 0 0 0 0 0 0 0 0 0", ""):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                changed = lines.copy()
                changed[101] = changed[101].replace(suffix, bad)
                measure(read_log(changed), 12)
        with self.assertRaisesRegex(ValueError, "no client samples"):
            measure([replace(s, client=(0, 127, 10) + (0,) * 8) for s in samples], 12)
        with self.assertRaisesRegex(ValueError, "no recognized client"):
            measure([replace(s, client=(0, 127, 10, 10) + (0,) * 7) for s in samples], 12)
        with self.assertRaisesRegex(ValueError, "ambiguous sample timestamps"):
            measure([replace(s, ticks=1 << 31) for s in samples], 12)

    def test_incomplete_or_restarted(self):
        lines = list(fixture())
        for bad in (lines[:-1], lines + lines, lines[:25] + lines[27:]):
            with self.assertRaises(ValueError):
                read_log(bad)
        with self.assertRaises(ValueError):
            measure(read_log(lines[:-2]), 80)

    def test_invalid_interval(self):
        for key in ("flips", "blts", "primary", "unlocks", "locks", "errors", "rects",
                    "allblt", "fastblt", "address", "pitch", "width", "bpp", "ticks"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                samples = read_log(fixture())
                s = samples[50]
                samples[50] = replace(s, **{key: 1})
                measure(samples, 12)


if __name__ == "__main__":
    unittest.main()
