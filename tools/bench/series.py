"""Compare alternating 486 control/candidate results from bench.py."""
import argparse
import json
from pathlib import Path
from statistics import median

import bench

PROFILE = "486-20m"
FIXED = Path(__file__).resolve().parents[2] / "docs/bench/i09-486.json"
WIN98 = FIXED.with_name("win98.json")


def profile(report, fixed):
    if report["system"] != "win98rw" or report["cpu"] != "486" or not report["qemu"]:
        raise ValueError("expected a win98rw 486 build and a QEMU version")
    for name in ("system", "cpu", "qemu", "dlls"):
        if report[name] != fixed[name]:
            raise ValueError(f"different {name}")
    return measurements(report)


def measurements(report):
    row = report["profiles"][PROFILE]
    if row.get("hung") or row.get("incomplete"):
        raise ValueError("unfinished desktop probe")
    if row["icount_shift"] != 5 or row["ram_mb"] != 20:
        raise ValueError("different 486 profile")
    for key in bench.invalid_metrics(row):
        raise ValueError(f"invalid {key}")
    return row


def regressions(new, old):
    return [k for k, _, _, _, rel, absolute in bench.METRICS
            if bench.compare_cell(k, new[k], old[k], rel, absolute, k != "free_kb")[1]]


def observations(pairs, fixed, parent, win98):
    """Flag individual samples even when the median passes."""
    if win98["system"] != "win98":
        raise ValueError("expected a Windows 98 reference")
    se = measurements(win98)
    refs = {"fixed": profile(fixed, fixed), "parent": profile(parent, fixed)}
    for index, (control, candidate) in enumerate(pairs, 1):
        for role, run in (("control", control), ("candidate", candidate)):
            row = profile(run, fixed)
            flags = {key: regressions(row, ref) for key, ref in refs.items()}
            if role == "candidate":
                flags["paired"] = regressions(row, profile(control, fixed))
            # Windows 98 is a separate historical comparison, without tolerances.
            flags["win98"] = [k for k, *_ in bench.METRICS
                              if (row[k] < se[k] if k == "free_kb" else row[k] > se[k])]
            if any(flags.values()):
                yield dict(pair=index, role=role,
                           review={k: v for k, v in flags.items() if v})


def summarize(runs, fixed):
    rows = [profile(run, fixed) for run in runs]
    if len({run["commit"] for run in runs}) != 1:
        raise ValueError("mixed revisions in one series")
    samples = {k: [row[k] for row in rows] for k, *_ in bench.METRICS}
    center = {k: median(v) for k, v in samples.items()}
    worst = {k: (min if k == "free_kb" else max)(v) for k, v in samples.items()}
    return {**runs[0], "profiles": {PROFILE: dict(center, icount_shift=5, ram_mb=20)},
            "samples": samples, "worst": worst}


def compare(pairs, fixed, parent):
    if len(pairs) < 3:
        raise ValueError("need at least three pairs")
    control = summarize([a for a, b in pairs], fixed)
    current = summarize([b for a, b in pairs], fixed)
    flags = {}
    for name, ref in (("fixed", fixed), ("parent", parent), ("control", control)):
        old = profile(ref, fixed)
        new = current["profiles"][PROFILE]
        flags[name] = regressions(new, old)
    return dict(current, control=control, regressions=flags,
                references={"fixed": fixed["commit"], "parent": parent["commit"]})


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument("--capture", nargs="+", type=Path, metavar="RUN",
                      help="save a local reference from at least three results.json files")
    mode.add_argument("--pair", nargs=2, metavar=("CONTROL", "CANDIDATE"),
                      type=Path, action="append", help="two results.json files")
    p.add_argument("--fixed", type=Path, help="local fixed reference (default: I09)")
    p.add_argument("--prev", type=Path, help="previous desktop series")
    p.add_argument("--out", type=Path)
    a = p.parse_args(argv)
    if a.capture:
        if not a.out or a.prev or a.fixed or len(a.capture) < 3:
            p.error("use --capture RUN RUN RUN ... --out NEW_FILE")
    elif not a.prev:
        p.error("--pair requires --prev")

    def read(path):
        return json.loads(path.read_text(encoding="utf-8"))

    def individual(path):
        report = read(path)
        if "samples" in report:
            raise ValueError(f"{path}: expected an individual run")
        return report

    try:
        files = a.capture or [path for pair in a.pair for path in pair]
        if len({(s.st_dev, s.st_ino) for s in map(Path.stat, files)}) != len(files):
            raise ValueError("repeated input file")
        protected = files + [a.prev, a.fixed, FIXED, WIN98]
        if a.out and a.out.exists() and any(a.out.samefile(f) for f in protected if f):
            raise ValueError("output would overwrite an input")
        if a.capture:
            runs = [individual(path) for path in files]
            result = summarize(runs, runs[0])
            if not result["commit"]:
                raise ValueError("missing reference revision")
            with a.out.open("x", encoding="utf-8") as output:
                json.dump(result, output, indent=2)
                output.write("\n")
            print("Saved", len(runs), "runs of", result["commit"], result["qemu"], "to", a.out)
            return 0
        fixed, parent = read(a.fixed or FIXED), read(a.prev)
        pairs = [(individual(x), individual(y)) for x, y in a.pair]
        result = compare(pairs, fixed, parent)
        se = read(WIN98)
        result["win98_qemu"] = se["qemu"]
        result["observations"] = list(observations(pairs, fixed, parent, se))
        if a.out:
            a.out.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    except (KeyError, TypeError, ValueError, OSError) as err:
        p.error(str(err))
    print(f"{'metric':24} {'fixed':>10} {'parent':>10} {'control':>10} {'median':>10} {'worst':>10}")
    for key, *_ in bench.METRICS:
        values = [r["profiles"][PROFILE][key] for r in (fixed, parent, result["control"], result)]
        print(f"{key:24}", " ".join(f"{v:10}" for v in values + [result["worst"][key]]))
    for ref, names in result["regressions"].items():
        if names:
            print("Review against", ref, *names)
    for obs in result["observations"]:
        for ref, names in obs["review"].items():
            print("Review pair", obs["pair"], obs["role"], "against", ref, *names)
    return int(any(result["regressions"].values()))


if __name__ == "__main__":
    raise SystemExit(main())
