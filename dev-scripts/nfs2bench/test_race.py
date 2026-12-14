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
