#!/usr/bin/env python3
"""Measure complete 60 s race windows in a single profiled DDRAP FPS.LOG."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
from dataclasses import dataclass
from pathlib import Path


@dataclass(frozen=True)
class Sample:
    ms: int
    flips: int
    blts: int
    unlocks: int
    primary: int
    ticks: int
    locks: int
    lock_ticks: int
    unlock_ticks: int
    held: int
    rects: int
    errors: int
    allblt: int
    fastblt: int
    gmask: int
    pitch: int
    width: int
    height: int
    address: int
    flags: int
    bpp: int
    gaps: tuple = ()   # optional four (count, ticks) pairs and wrapper ticks

    def racing(self):
        return (self.width, self.height, self.bpp) == (640, 480, 8)


def read_log(lines):
    """Pair cumulative totals with COST deltas for the interval ending at ms."""
    samples = []
    totals = None
    for n, line in enumerate(lines, 1):
        fields = line.split()
        if not fields:
            continue
        if totals is None:
            if len(fields) != 5 or not all(f.isdecimal() for f in fields):
                raise ValueError(f"line {n}: expected five counters")
            totals = list(map(int, fields))
            if samples:
                last = samples[-1]
                if totals[0] <= last.ms or any(a < b for a, b in zip(
                        totals[1:], (last.flips, last.blts, last.unlocks, last.primary))):
                    raise ValueError(f"line {n}: clock or counters reset")
        else:
            if len(fields) not in (18, 27) or fields[0] != "COST" or int(fields[1]) != totals[0]:
                raise ValueError(f"line {n}: missing or mismatched COST record")
            values = [int(f, 16 if i in (11, 15, 16) else 10)
                      for i, f in enumerate(fields[2:], 2)]
            if min(values) < 0 or max(values) > 0xffffffff:
                raise ValueError(f"line {n}: invalid COST field")
            gaps = tuple(values[16:])
            if samples and bool(gaps) != bool(samples[-1].gaps):
                raise ValueError(f"line {n}: gap profiling changed")
            samples.append(Sample(*totals, *values[:16], gaps))
            totals = None
    if totals is not None:
        raise ValueError("incomplete final interval")
    return samples


def measure(samples, offset):
    origin = next((s.ms for s in samples if s.racing() and s.locks >= 8), None)
    if origin is None:
        raise ValueError("no 640x480x8 race sample with at least eight Locks")
    start = next((s for s in samples if s.ms >= origin + offset * 1000), None)
    if not start or samples[-1].ms < start.ms + 60000:
        raise ValueError(f"incomplete window at +{offset} s")
    if not start.racing() or start.pitch < start.width or not start.address:
        raise ValueError(f"{start.ms} ms: invalid primary at window start")
    prev = start
    ticks = calls = held = 0
    gaps = [0] * 9
    for s in samples:
        if s.ms <= start.ms or s.ms > start.ms + 60000:
            continue
        if not s.racing() or s.address != start.address or s.pitch != start.pitch:
            raise ValueError(f"{s.ms} ms: primary changed")
        if s.flips != prev.flips or s.blts != prev.blts or s.allblt or s.fastblt:
            raise ValueError(f"{s.ms} ms: Blt, BltFast or Flip")
        if (s.errors or s.rects or not s.locks or s.locks != s.primary - prev.primary
                or s.locks != s.unlocks - prev.unlocks):
            raise ValueError(f"{s.ms} ms: unmatched, partial or failed Lock/Unlock")
        if bool(s.ticks) != bool(start.ticks) or s.lock_ticks + s.unlock_ticks + s.held > s.ticks:
            raise ValueError(f"{s.ms} ms: inconsistent timing")
        if s.gaps:
            if not s.ticks or sum(s.gaps[:8:2]) != s.locks:
                raise ValueError(f"{s.ms} ms: unmatched gaps")
            low = 0
            for i, high in enumerate((1 << 16, 1 << 20, 1 << 22, 1 << 32)):
                n, elapsed = s.gaps[2 * i : 2 * i + 2]
                if not n * low <= elapsed <= n * (high - 1):
                    raise ValueError(f"{s.ms} ms: inconsistent gap bucket {i}")
                low = high
            for i, value in enumerate(s.gaps):
                gaps[i] += value
        ticks += s.ticks
        calls += s.lock_ticks + s.unlock_ticks
        held += s.held
        prev = s
    seconds = (prev.ms - start.ms) / 1000
    if seconds < 58:
        raise ValueError(f"only {seconds:.3f} complete seconds at +{offset} s")
    count = prev.primary - start.primary
    result = (f"+{offset} s ({start.ms}..{prev.ms} ms)  {count} / {seconds:.3f} s"
              f" = {count / seconds:.3f}/s  pitch {start.pitch}  Lock {start.address:08x}")
    if ticks:
        result += (f"  Lock+Unlock {calls / count:.1f} ticks ({100 * calls / ticks:.4f}%)"
                   f"  held {100 * held / ticks:.4f}%")
    if start.gaps:
        result += (f"\n  ticks per update: Unlock wrapper {gaps[8] / count:.1f}"
                   f"  until next Lock {sum(gaps[1:8:2]) / count:.1f}")
        for i, label in enumerate(("<2^16", "[2^16,2^20)", "[2^20,2^22)", ">=2^22")):
            n, elapsed = gaps[2 * i : 2 * i + 2]
            result += f"\n    {label} ticks: {n} gaps, {elapsed / count:.1f} ticks/update"
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--offset", type=int, choices=(12, 80), action="append",
                        help="seconds from the first race sample (default: both windows)")
    args = parser.parse_args()
    try:
        with args.log.open(encoding="ascii") as f:
            samples = read_log(f)
        results = [measure(samples, off) for off in args.offset or [12, 80]]
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    print(*results, sep="\n")


if __name__ == "__main__":
    main()
