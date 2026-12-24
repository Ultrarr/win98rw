#!/usr/bin/env python3
"""Turns W32PROBE /B logs into results.json and report.md (docs/BENCH.md).

    bench.py --build build --baseline docs/bench/win98.json --out build/bench \
        [--prev old/results.json] [--strict] NAME:SHIFT:RAM_MB:LOG ...

NAME is the profile (486-20m, ...), SHIFT the -icount shift it ran with,
RAM_MB the machine's memory, LOG the debug console log with the probe's
lines. --system win98 measures Windows 98 instead: no --build, the module
sizes come from the probe's Toolhelp MOD lines and --kernel-kb gives the
size of VMM32.VXD. Without --baseline no Windows 98 column is shown.

Every metric is "lower is better". A metric is a regression against --prev
when it grew by more than its threshold (relative and absolute, both must
be exceeded); --strict then exits with status 1.
"""
import argparse
import json
import math
import os
import re
import struct
import sys

# key, label, unit, digits, relative threshold, absolute threshold
METRICS = [
    ("boot_ms", "Boot to desktop (power-on to StartUp)", "ms", 0, 0.05, 20),
    ("used_kb", "Memory used at the desktop", "KB", 0, 0.02, 64),
    ("free_kb", None, "KB", 0, None, None),          # shown, not judged
    ("idle_cpu_pct", "CPU taken by the idle system", "%", 1, None, 1.0),
    ("launch_exit_ms", "Start and exit of a Win32 program", "ms", 1, 0.05, 1),
    ("launch_window_ms", "Start of a program that opens a window", "ms", 1, 0.05, 1),
    ("launch_fm_ready_ms", "Start of FM.EXE until it is ready for input", "ms", 1, 0.05, 1),
    ("ui_window_ms", "Create, paint and close a window", "ms", 2, 0.05, 0.1),
    ("ui_post_us", "PostMessage + GetMessage round trip", "µs", 1, 0.05, 0.5),
    ("ui_send_us", "SendMessage to the shell (another process)", "µs", 1, 0.05, 1),
    ("file_open_us", "Open and close a file by name", "µs", 0, 0.05, 5),
    ("file_find_us", "List a folder of 32 files (FindFirstFile/FindNextFile)", "µs", 0, 0.05, 20),
    ("file_small_us", "Create, write 1 KB, close and delete a file", "µs", 0, 0.05, 20),
    ("file_write_ms", "Write 256 KB to a new file", "ms", 1, 0.05, 1),
    ("file_read_ms", "Read 256 KB from a file", "ms", 1, 0.05, 1),
    ("dll_kb", "System Win32 DLLs in memory", "KB", 0, 0.02, 4),
    ("kernel_kb", "Kernel image (VMM32.VXD / W98RW.SYS)", "KB", 0, 0.02, 4),
]
LABELS = {k: l for k, l, *_ in METRICS}
# the builds of the Makefile's CPU=
CPU_BUILDS = {"486": "486", "pmmx": "Pentium MMX", "p2": "Pentium II/Crusoe"}
LABELS["free_kb"] = "Memory free at the desktop"


def kv(line):
    return dict(m.groups() for m in re.finditer(r"(\w+)=(\S+)", line))


def parse_log(path, shift, ram_mb):
    r = {}
    mods = {}
    with open(path, "rb") as f:
        text = f.read().decode("latin-1")
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("PROBE start_ms="):
            d = kv(line)
            if d.get("tsc") == "1":
                r["boot_ms"] = float(d["boot_us"]) / 1000
        elif line.startswith("MEM "):
            d = kv(line)
            r["free_kb"] = int(d["avail_phys_kb"])
            r["used_kb"] = ram_mb * 1024 - int(d["avail_phys_kb"])
        elif line.startswith("IDLE "):
            d = kv(line)
            ran = int(d["chunks"]) * int(d["chunk_insns"])
            possible = float(d["span_us"]) * 1000 / (1 << shift)
            r["idle_cpu_pct"] = max(0.0, 100 * (1 - ran / possible))
        elif line.startswith("LAUNCH "):
            d = kv(line)
            for k, v in (("exit_us", "launch_exit_ms"), ("window_us", "launch_window_ms"),
                         ("fm_ready_us", "launch_fm_ready_ms")):
                if d.get(k) == "hung":
                    r.setdefault("hung", []).append(v)
                elif float(d.get(k, 0)) > 0:
                    r[v] = float(d[k]) / 1000
        elif line.startswith("UI "):
            d = kv(line)
            r["ui_window_ms"] = float(d["window_us"]) / 1000
            r["ui_post_us"] = float(d["post_us"])
            if float(d.get("send_shell_us", 0)) > 0:
                r["ui_send_us"] = float(d["send_shell_us"])
        elif line.startswith("FILES "):
            d = kv(line)
            for k, v, div in (("open_us", "file_open_us", 1), ("find_us", "file_find_us", 1),
                              ("small_us", "file_small_us", 1), ("write_us", "file_write_ms", 1000),
                              ("read_us", "file_read_ms", 1000)):
                if d.get(k) == "hung":
                    r.setdefault("hung", []).append(v)
                elif float(d.get(k, 0)) > 0:
                    r[v] = float(d[k]) / div
        elif line.startswith("MOD "):
            m = re.match(r"MOD pid=\w+ size=(\d+) (.*)", line)
            if m:
                mods[m.group(2).upper()] = int(m.group(1))
    if "PROBE done" not in text:
        r["incomplete"] = True
    return r, mods


# ---- PE image sizes of the system DLLs win98rw loads at the desktop -------

def pe_info(path):
    """(SizeOfImage, [imported DLL names]) of a PE file."""
    with open(path, "rb") as f:
        data = f.read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsz = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    size_image = struct.unpack_from("<I", data, opt + 56)[0]
    imp_rva = struct.unpack_from("<I", data, opt + 104)[0]
    secs = []
    for i in range(nsec):
        s = opt + optsz + 40 * i
        vsize, va, rawsize, raw = struct.unpack_from("<IIII", data, s + 8)
        secs.append((va, max(vsize, rawsize), raw))

    def off(rva):
        for va, sz, raw in secs:
            if va <= rva < va + sz:
                return rva - va + raw
        return None

    names = []
    o = off(imp_rva) if imp_rva else None
    while o is not None and o + 20 <= len(data):
        name_rva = struct.unpack_from("<I", data, o + 12)[0]
        if not name_rva:
            break
        n = off(name_rva)
        names.append(data[n:data.index(b"\0", n)].decode("latin-1").upper())
        o += 20
    return size_image, names


def win98rw_modules(build, roots=("SHELL.EXE", "W32PROBE.EXE")):
    """Sum of SizeOfImage of our DLLs reachable from the desktop programs."""
    files = {f.upper(): os.path.join(build, f) for f in os.listdir(build)}
    seen, todo, total = set(), list(roots), 0
    while todo:
        n = todo.pop()
        if n in seen or n not in files:
            continue
        seen.add(n)
        size, imports = pe_info(files[n])
        if n.endswith(".DLL"):
            total += size
        todo.extend(imports)
    return total // 1024, sorted(x for x in seen if x.endswith(".DLL"))


# ---- report ----------------------------------------------------------------

def fmt(v, digits):
    if v is None:
        return "–"
    return f"{v:,.{digits}f}"


def val(v, digits, unit):
    return "–" if v is None else f"{fmt(v, digits)} {unit}"


def pct(new, old):
    if old in (None, 0) or new is None:
        return None
    return (new - old) / old * 100


def compare_cell(key, new, old, rel, absd, judge):
    """Text for new against old, and whether it is a regression."""
    if new is None or old is None:
        return "–", False
    d = new - old
    worse = judge and rel is not None and d > 0 and d > abs(old) * rel and d > absd
    if key == "idle_cpu_pct":
        worse = judge and d > absd
        txt = f"{d:+.1f} pp"
    else:
        p = pct(new, old)
        if p is None:
            txt = f"{d:+g}"
        elif p >= 100:
            txt = f"×{new / old:.1f}"
        else:
            txt = f"{p:+.0f} %"
    better = d < 0 and (rel is None or -d > abs(old) * (rel or 0)) and -d > (absd or 0)
    if worse:
        return f"⚠️ {txt}", True
    if better:
        return f"✅ {txt}", False
    return txt, False


def invalid_metrics(row):
    for key, *_ in METRICS:
        value = row.get(key)
        if type(value) not in (int, float) or not math.isfinite(value) or value < 0:
            yield key


def check_previous(result, previous):
    """Strict comparisons require a complete control on the same machine."""
    for key in ("system", "cpu", "qemu"):
        if result.get(key) != previous.get(key):
            raise ValueError(f"previous run has a different {key}")
    for name, row in result["profiles"].items():
        old = previous["profiles"].get(name)
        if not isinstance(old, dict) or old.get("hung") or old.get("incomplete"):
            raise ValueError(f"missing or unfinished previous profile {name}")
        for key in ("icount_shift", "ram_mb"):
            if old.get(key) != row[key]:
                raise ValueError(f"different {key} for {name}")
        for key in invalid_metrics(old):
            raise ValueError(f"missing or invalid previous {key} for {name}")


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--build")
    ap.add_argument("--baseline")
    ap.add_argument("--prev")
    ap.add_argument("--out", required=True)
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--system", default="win98rw")
    ap.add_argument("--kernel-kb", type=int)
    ap.add_argument("runs", nargs="+")
    a = ap.parse_args(argv)
    results = os.path.join(a.out, "results.json")

    def reference(path):
        if not path:
            return None
        try:
            for dest in (results, os.path.join(a.out, "report.md")):
                if os.path.exists(dest) and os.path.samefile(path, dest):
                    ap.error(f"output would overwrite {path}")
            with open(path, encoding="utf-8") as f:
                data = json.load(f)
            if not isinstance(data, dict) or not isinstance(data.get("profiles"), dict):
                ap.error(f"no profiles in {path}")
            return data
        except (OSError, ValueError) as err:
            ap.error(str(err))

    base, prev = reference(a.baseline), reference(a.prev)

    res = {"system": a.system, "profiles": {}}
    if a.system == "win98rw":
        dll_kb, dlls = win98rw_modules(a.build)
        kernel_kb = os.path.getsize(os.path.join(a.build, "W98RW.SYS")) // 1024
        res["dlls"] = dlls
        sha = os.environ.get("GITHUB_SHA") or os.popen(
            "git -C '%s' rev-parse --short HEAD 2>/dev/null" % a.build).read().strip()
        res["commit"] = sha[:7]
        res["cpu"] = os.environ.get("CPU") or "486"      # the build (Makefile CPU=)
    else:
        dll_kb, kernel_kb = None, a.kernel_kb
    res["qemu"] = os.popen("${QEMU:-qemu-system-i386} --version").readline().strip()
    for spec in a.runs:
        name, shift, ram, log = spec.split(":", 3)
        r, mods = parse_log(log, int(shift), int(ram))
        if a.system != "win98rw":
            r["dll_kb"] = sum(v for k, v in mods.items() if k.endswith(".DLL")) // 1024
        else:
            r["dll_kb"] = dll_kb
        if kernel_kb is not None:
            r["kernel_kb"] = kernel_kb
        r = {k: round(v, 3) if isinstance(v, float) else v for k, v in r.items()}
        r["icount_shift"] = int(shift)
        r["ram_mb"] = int(ram)
        if a.system == "win98rw" and a.strict:
            missing = list(invalid_metrics(r))
            if missing:
                r["incomplete"] = True
                print(f"{name}: missing or invalid measurements:", *missing)
        res["profiles"][name] = r

    if a.strict and prev:
        try:
            check_previous(res, prev)
        except ValueError as err:
            ap.error(str(err))
    os.makedirs(a.out, exist_ok=True)
    with open(results, "w", encoding="utf-8") as f:
        json.dump(res, f, indent=1, sort_keys=True)

    lines, regressions, behind = [], [], []
    title = "win98rw" + (f" {res['commit']}" if res.get("commit") else "")
    if res.get("cpu"):
        title += f", {CPU_BUILDS.get(res['cpu'], res['cpu'])} build"
    lines.append(f"## Speed and memory: {title}\n")
    lines.append("QEMU with a deterministic clock (`-icount`), see docs/BENCH.md. "
                 "Lower is better everywhere except free memory. ✅ better, ❌ worse "
                 "than Windows 98; ⚠️ worse than the previous run by more than the "
                 "threshold.\n")
    if prev:
        pcpu = prev.get("cpu") or "486"
        lines.append(f"Previous run: {prev.get('commit') or 'earlier results'}, "
                     f"{CPU_BUILDS.get(pcpu, pcpu)} build.\n")
    for name, r in res["profiles"].items():
        bp = (base or {}).get("profiles", {}).get(name, {})
        pp = (prev or {}).get("profiles", {}).get(name, {})
        mips = 1000 / (1 << r["icount_shift"])
        lines.append(f"### {name} ({r['ram_mb']} MB, {mips:.0f} MIPS)\n")
        for k in r.get("hung", []):
            lines.append(f"**{LABELS[k]}: the process did not exit (hung).**\n")
            regressions.append(f"{name}: {LABELS[k]}: the process hung")
        if r.get("incomplete"):
            lines.append("**The probe did not finish: some numbers are missing.**\n")
            regressions.append(f"{name}: the probe did not finish")
        hdr = "| Metric | Windows 98 | win98rw | vs Windows 98 |"
        sep = "|---|---:|---:|---:|"
        if prev:
            hdr += " vs previous |"
            sep += "---:|"
        lines += [hdr, sep]
        for key, label, unit, digits, rel, absd in METRICS:
            label = LABELS[key]
            new, old98, oldp = r.get(key), bp.get(key), pp.get(key)
            if new is None and old98 is None:
                continue
            judge = key != "free_kb"
            if key == "free_kb":
                # more free memory is better
                p = pct(new, old98)
                if p is None:
                    c98 = "–"
                elif p >= 100:
                    c98 = f"✅ ×{new / old98:.1f}"
                else:
                    c98 = ("✅ " if p > 0 else "❌ " if p < 0 else "") + f"{p:+.0f} %"
            else:
                c98, _ = compare_cell(key, new, old98, 0.0, 0.0, True)
                c98 = c98.replace("⚠️", "❌")
            if c98.startswith("❌"):
                behind.append(f"{name}: {label} {fmt(new, digits)} {unit} against "
                              f"{fmt(old98, digits)} {unit} on Windows 98 ({c98[2:]})")
            row = f"| {label} | {val(old98, digits, unit)} | {val(new, digits, unit)} | {c98} |"
            if prev:
                cp, bad = compare_cell(key, new, oldp, rel, absd, judge)
                if bad:
                    regressions.append(f"{name}: {label} {fmt(oldp, digits)} -> "
                                       f"{fmt(new, digits)} {unit}")
                row += f" {cp} |"
            lines.append(row)
        lines.append("")
    if res.get("dlls"):
        lines.append("win98rw DLLs at the desktop: " + ", ".join(res["dlls"]) + ".\n")
    # what needs a look goes first, where the summary is opened
    head = []
    if behind:
        head.append(f"> [!CAUTION]\n> **Behind Windows 98 on {len(behind)} "
                    f"metric{'s' if len(behind) > 1 else ''}** (speed is the point of win98rw):")
        head += [f"> - {x}" for x in behind]
        head.append("")
    if regressions:
        head.append(f"> [!WARNING]\n> **Review {len(regressions)} "
                    f"metric{'s' if len(regressions) > 1 else ''}:**")
        head += [f"> - {x}" for x in regressions]
        head.append("")
    if not behind and not regressions and base:
        head.append("No measured loss against Windows 98.\n")
    lines[2:2] = head
    with open(os.path.join(a.out, "report.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    if os.environ.get("GITHUB_ACTIONS"):
        # annotations: on the run's page and in the pull request's checks
        for x in behind:
            print(f"::error title=Behind Windows 98::{x}")
        for x in regressions:
            print(f"::warning title=Speed regression::{x}")
    return 1 if regressions and a.strict else 0


if __name__ == "__main__":
    sys.exit(main())
