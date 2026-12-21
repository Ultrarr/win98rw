#!/usr/bin/env python3
"""Compare matched 486 wait probe logs. See docs/testing/win32.md."""
import argparse
import json
from pathlib import Path
import re
from statistics import median

WAITS = {"idle": 0, "small": 32768, "flush_small": 32768, "large": 2097152,
         "flush_large": 2097152, "ini": 524309, "first": 1, "warm": 100, "hold": 1}
READS = ("ReadFile.4096", "ReadFile.65536", "ReadFile.262144",
         "_lread.4096", "_hread.65536", "CopyFileA.0")
TRACES = ("DISKCLOCK ", "KFSWAIT ", "KFLUSH ", "LOADTRACE ", "KSEG ", "SLICED ", "BPH ", "BH7 ")


def check_profile(paths, case):
    """Old debugcon logs have no launch record. Never mix them with tagged logs."""
    cpu = "486" if case in ("memory", "wait-plain") else "486,tsc=on"
    bps = 0 if case in ("memory", "wait-plain", "wait-fast") else 1048576
    shift = "5" if case.startswith("disk-icount-") else "off"
    disk = "off" if case.endswith("-off") else "on"
    expected = f"BENCHCFG cpu={cpu} ram=20 bps={bps} icount={shift} diskwait={disk}"
    stamped = 0
    for path in paths:
        lines = path.read_bytes().decode("latin-1").splitlines()
        if any(s.startswith(TRACES) for s in lines):
            raise ValueError(f"{path}: separate instrumented timing")
        headers = [s for s in lines if s.startswith("BENCHCFG")]
        if headers:
            if headers != [expected]:
                raise ValueError(f"{path}: expected {expected}")
            stamped += 1
    if stamped not in (0, len(paths)):
        raise ValueError("mixed tagged and untagged logs")


def memory(rows):
    """One warm-up, then ten complete FM lifetimes on a 20 MiB guest."""
    cycles = ["warmup"] + [f"cycle.{i}" for i in range(1, 11)]
    if list(rows) != ["idle", *cycles, "summary", "done"]:
        raise ValueError("incomplete or out-of-order FM cycle")
    total = rows["idle"]["total_kb"]
    idle = rows["idle"]["free_kb"]
    # GlobalMemoryStatus reports 20352 KiB of the nominal 20 MiB on QEMU.
    if total != 20352 or not 0 < idle <= total:
        raise ValueError("different guest memory")
    values = {"idle.free_kb": idle}
    for i, name in enumerate(cycles):
        r = rows[name]
        if not (r["index"] == i and r["samples"] >= 12 and
                0 < r["min_kb"] <= r["ready_kb"] <= total and 0 < r["after_kb"] <= total):
            raise ValueError(f"invalid FM sample: {name}")
        for k in ("min_kb", "ready_kb", "after_kb"):
            values[f"{name}.{k}"] = r[k]
    warm = rows["warmup"]["after_kb"]
    last = rows[cycles[-1]]["after_kb"]
    summary = dict(warm_kb=warm, min_kb=min(rows[k]["min_kb"] for k in cycles[1:]),
                   after_kb=last, retained_kb=warm - last)
    if rows["summary"] != summary:
        raise ValueError("inconsistent FM summary")
    values.update({f"summary.{k}": v for k, v in summary.items()})
    return values


def parse(path, probe, cold=False, dual=False, *, with_base=False):
    lines = path.read_bytes().decode("latin-1").splitlines()
    if any("FAIL" in s or "panic:" in s.lower() or "watchdog:" in s for s in lines):
        raise ValueError(f"{path}: failed guest check")
    rows = {}
    for line in lines:
        if not line.startswith(probe + " "):
            continue
        parts = line.split()
        if len(parts) < 2:
            raise ValueError(f"{path}: missing row name")
        name = parts[1]
        if name == "BG" and not re.fullmatch(r"DISKBG BG(?: \d+){16} total_pct=\d+", line):
            raise ValueError(f"{path}: expected 16 background samples")
        items = re.findall(r"(\w+)=(\S+)", line)
        fields = dict(items)
        if len(fields) != len(items) or (name in ("start", "done") and len(parts) != 2):
            raise ValueError(f"{path}: malformed {name} row")
        if probe == "MEMCHECK" and name == "cycle":
            name += "." + fields["index"]
        if name == "RDBG":
            name = fields.pop("api") + "." + fields.pop("chunk")
        if name in rows:
            raise ValueError(f"{path}: duplicate {name}")
        rows[name] = {k: int(v) for k, v in fields.items()}
    if probe == "MEMCHECK":
        return memory(rows)
    if probe == "WAITPROBE":
        spec = {name: "ms peer gap_ms ticks late_ms" for name in WAITS}
        spec.update(memory="before_kb loaded_min_kb after_kb", contender="ms")
        valid = all(rows.get(name, {}).get("units") == n for name, n in WAITS.items())
        calibration = [s for s in lines if s.startswith("WAITCLOCK ")]
        if dual:
            if len(calibration) != 1 or not re.fullmatch(r"WAITCLOCK tsc_per_ms=[1-9]\d*", calibration[0]):
                raise ValueError(f"{path}: missing or invalid TSC calibration")
            for name in WAITS:
                spec[name] += " ticks_ms"
        elif calibration or any("ticks_ms" in row for row in rows.values()):
            raise ValueError(f"{path}: TSC timings require the separate wait-cold-tsc case")
        if cold:
            valid &= rows.get("displaced", {}).get("bytes") == 2097152
        else:
            valid &= "displaced" not in rows
        order = ["start", *WAITS, "contender", "done"]
        order.insert(order.index("hold"), "memory")
        if cold:
            order.insert(order.index("ini"), "displaced")
        valid &= list(rows) == order
    else:
        spec = {name: "ms cpu_pct tick_late_max_ms ticks" for name in READS}
        spec.update(WRITE="ms", BG="total_pct", FLUSH="ms", READ="kb_per_s ms")
        if with_base:
            spec["BASE"] = "rounds_per_100ms tsc_per_ms"
        valid = (all(rows.get(name, {}).get("bytes") == 2097152 for name in READS)
                 and rows.get("READ", {}).get("bytes") == 4194304)
        valid &= list(rows) == ["BASE", "WRITE", "BG", "FLUSH", "READ", *READS, "done"]
        valid &= all(rows.get("BASE", {}).get(k, 0) > 0 for k in ("rounds_per_100ms", "tsc_per_ms"))
    if not valid or not rows or next(reversed(rows)) != "done":
        raise ValueError(f"{path}: incomplete or different workload")
    try:
        values = {f"{name}.{k}": rows[name][k] for name in sorted(spec) for k in spec[name].split()}
    except KeyError as err:
        raise ValueError(f"{path}: missing measurement {err}") from err
    if probe == "WAITPROBE" and dual:
        values["tsc_per_ms"] = int(calibration[0].split("=")[1])
    if any(v < 0 for v in values.values()):
        raise ValueError(f"{path}: negative counter")
    return values


def samples(paths, probe, cold=False, dual=False, *, with_base=False):
    runs = [parse(path, probe, cold, dual, with_base=with_base) for path in paths]
    return {k: [run[k] for run in runs] for k in runs[0]}


def reference(path, case, current):
    old = json.loads(path.read_text(encoding="utf-8"))[case]
    if not isinstance(old, dict) or old.keys() != current.keys():
        raise ValueError(f"{path}: reference metrics differ")
    counts = set()
    for key, nums in old.items():
        if not isinstance(nums, list) or not nums or any(
                type(n) is not int or (n < 0 and key != "summary.retained_kb") for n in nums):
            raise ValueError(f"{path}: invalid observations for {key}")
        if key == "tsc_per_ms" and not all(nums):
            raise ValueError(f"{path}: missing TSC calibration")
        counts.add(len(nums))
    if len(counts) != 1:
        raise ValueError(f"{path}: inconsistent run counts")
    return old


def displayed(values):
    """Combine intervals from the same boot before comparing medians."""
    if "large.ms" not in values:
        return values
    totals = [a + b for a, b in zip(values["large.ms"], values["flush_large.ms"])]
    return {**values, "write_and_flush.ms": totals}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("case", choices=("wait-slow", "wait-fast", "wait-plain", "wait-cold",
                                    "wait-cold-tsc", "disk-on", "disk-off", "disk-icount-on",
                                    "disk-icount-off", "memory"))
    p.add_argument("logs", nargs="+", type=Path)
    p.add_argument("--fixed", type=Path, help="original 486 measurements")
    p.add_argument("--prev", type=Path, help="previous build")
    p.add_argument("--control", type=Path, help="interleaved control series")
    p.add_argument("--out", type=Path)
    a = p.parse_args()
    try:
        inputs = list(a.logs)
        if len({(s.st_dev, s.st_ino) for s in map(Path.stat, inputs)}) != len(inputs):
            p.error("repeated guest log")
        check_profile(a.logs, a.case)
        probe = {"wait": "WAITPROBE", "disk": "DISKBG", "memory": "MEMCHECK"}[a.case.split("-")[0]]
        current = samples(a.logs, probe, cold=a.case in ("wait-cold", "wait-cold-tsc"),
                          dual=a.case == "wait-cold-tsc", with_base=True)
        report = {a.case: current}
        if probe == "DISKBG":
            # Keep the denominators in log order without changing reference metrics.
            report[a.case + "-calibration"] = {
                key: current.pop("BASE." + key) for key in ("rounds_per_100ms", "tsc_per_ms")
            }
        refs = {}
        for name in ("fixed", "prev", "control"):
            path = getattr(a, name)
            if path:
                inputs.append(path)
                refs[name] = reference(path, a.case, current)
        if "control" in refs and len(next(iter(refs["control"].values()))) != len(a.logs):
            p.error("need one interleaved control per candidate run")
        if a.out:
            if a.out.exists() and any(a.out.samefile(path) for path in inputs):
                p.error("output would overwrite an input")
            a.out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    except (KeyError, OSError, TypeError, ValueError) as err:
        p.error(str(err))
    print(f"{a.case}, {len(a.logs)} runs")
    current = displayed(current)
    refs = {name: displayed(r) for name, r in refs.items()}
    header = "".join(f"{name + ' median':>16}" for name in refs)
    if "control" in refs:
        header += f"{'paired delta':>16}"
    print(f"{'metric':38} {'min':>10} {'median':>10} {'max':>10}{header}")
    for key, nums in current.items():
        comparison = "".join(f"{median(r[key]):16}" for r in refs.values())
        if "control" in refs:
            change = median(n - c for n, c in zip(nums, refs["control"][key]))
            comparison += f"{change:16}"
        print(f"{key:38} {min(nums):10} {median(nums):10} {max(nums):10}{comparison}")


if __name__ == "__main__":
    main()
