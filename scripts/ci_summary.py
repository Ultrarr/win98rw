"""Turn CI output and guest logs into a bounded GitHub step summary."""

import argparse
from collections import Counter
from pathlib import Path
import re


# Use the QEMU runner's verdict. A guest can print DONE even if a program
# never started, and some runs intentionally crash or reject an old CPU.
RUN = re.compile(r"^(PASS|FAIL) ([\w.-]+)(?:[: ]|$)")
FAILURE = re.compile(r"^([A-Z0-9]+): FAIL\b[ :#]*(\d+)?[: ]*(.*)")
COMPONENTS = {
    "DSTEST": ("DirectSound", "tests/dstest.c", "sound"),
    "SNDTEST": ("WINMM", "tests/sndtest.c", "sound"),
    "SNDGAP": ("WINMM", "tests/sndgap.c", "sound"),
    "DSHWTEST": ("DirectSound hardware buffers", "tests/dsdrv/dshwtest.c", "sound-native"),
    "RECTEST": ("Audio capture", "tests/rectest.c", "sound"),
    "DMTEST": ("DirectMusic", "tests/dmtest.c", ""),
    "DMKSTEST": ("WDM DirectMusic", "tests/dmkstest.c", ""),
    "KSPOS": ("WDM WavePci pins", "tests/kspos.c", ""),
    "MIDITEST": ("MIDI input", "tests/miditest.c", "sound-native"),
    "FATDOS": ("DOS FAT", "tests/fatdos.asm", ""),
    "FATW32": ("Win32 FAT", "tests/fatw32.c", ""),
    "GARTTEST": ("AGP GART", "tests/garttest.c", ""),
    "GUITEST": ("USER32 / GDI32", "tests/guitest.c", "user32"),
    "DXTEST": ("DirectDraw", "tests/dxtest.c", "ddraw"),
    "HALTEST": ("DirectDraw HAL", "tests/dxtest/hal*.inc", "ddraw-hal"),
    "SERTEST": ("Serial", "tests/sertest.c", "serial"),
    "SERDOS": ("Serial", "tests/serdos.asm", "serial"),
    "GLTEST": ("OpenGL", "tests/gltest.c", "opengl"),
    "GLSOFT": ("OpenGL in software", "tests/glsoft.c", "opengl"),
    "D3DTEST": ("Direct3D", "tests/d3dtest.c", "d3d"),
    "D3D8TEST": ("Direct3D 8", "tests/d3d8test.c", "d3d"),
    "D3D9TEST": ("Direct3D 9", "tests/d3d9test.c", "d3d"),
    "REGTEST": ("Registry", "tests/regtest.c", "registry"),
    "APPTEST": ("Shell", "tests/apptest.c", "shell"),
    "FMTEST": ("File manager", "tests/fmtest.c", ""),
    "SHFTEST": ("SHFileOperation", "tests/shftest.c", ""),
    "DBGTEST": ("KERNEL32", "tests/dbgtest.c", "kernel32"),
    "EXITPROB": ("KERNEL32 / USER32", "tools/exitprobe/exitprobe.c", "exit"),
    "STKPROBE": ("KERNEL32", "tools/stkprobe/stkprobe.c", "exit"),
    "GDIEND": ("GDI32 / USER32", "tests/gdiend.c", "exit"),
    "STRTPROB": ("KERNEL32 / USER32", "tools/startprob/startprob.c", "start"),
    "CONDOS": ("KERNEL32 / DOS windows", "tests/condos.c", "start"),
    "CONTEST": ("KERNEL32", "tests/contest.c", "kernel32"),
    "W16TEST": ("Win16", "tests/w16test.c", "w16"),
    "W32TEST": ("KERNEL32", "tests/w32test.c", "kernel32"),
}


def lines(path):
    if path.is_file():
        with path.open(encoding="utf-8", errors="replace") as stream:
            for line in stream:
                yield line.strip()


def guest_failures(log):
    for line in lines(log):
        match = FAILURE.match(line)
        if match:
            name, number, reason = match.groups()
            yield name, (f" #{number}" if number else "") + (f"  {reason}" if reason else "")


def describe_run(run, logs, suite, cpu, groups):
    stem = run.split("-", 1)[0]
    target = suite
    if stem == "native":
        yield "Driver  W16SND.DRV + W16MID.DRV"
        target = "sound-native"
    elif stem == "ac97":
        yield "Driver  RWAC97.DLL"
        target = "sound-ac97"
    elif stem in ("serial", "sync", "restart"):
        target = "serial"
    # The two FAT boots share one verdict but have separate logs.
    names = {run, "test-" + run}
    fat = re.fullmatch(r"fatfsd-(486|pentium|pentium3)", run)
    if fat:
        names.update((run + "-write", run + "-read"))
    # FAT12 and FAT32, each by the kernel's file system and by the FSD
    if re.fullmatch(r"fatvol-(486|pentium|pentium3)", run):
        names.update(f"{run}-{fat}-{driver}-{boot}" for fat in (12, 32) for driver in ("kfs", "fsd") for boot in ("write", "read"))
    if re.fullmatch(r"volswap-(486|pentium|pentium3)", run):
        names.update(f"{run}-{case}" for case in ("12-kfs", "16-fsd", "32-kfs", "floppy-kfs", "floppy-names"))
    for log in sorted(logs.glob("**/*.log")):
        if log.stem not in names and not re.fullmatch(re.escape(run) + r"-\d+", log.stem):
            continue
        yield f"Log  {log.relative_to(logs)}"
        failures = Counter(guest_failures(log))
        for (name, detail), count in failures.most_common(4):
            yield f"{name}{detail}" + (f"  ({count} times)" if count > 1 else "")
            if name in COMPONENTS:
                component, source, focus = COMPONENTS[name]
                yield f"{component}  {source}"
                # Only suggest a focused run for the matching hardware.
                if not target and stem in ("486", "pentium", "pentium3"):
                    target = focus
    if target:
        profile = re.search(r"-(486|pentium3)(?:-|$)", run)
        selected = ""
        if profile and target in ("sound-native", "sound-ac97", "serial"):
            selected = f" PROFILES={profile[1]}"
        yield f"make test-{target} CPU={cpu}{selected}"
    elif fat:
        profile = fat[1]
        group = "main" if profile == "pentium" else "system"
        yield f"make test CPU={cpu} TEST_GROUPS={group} PROFILES={profile}"
    else:
        yield f"make test CPU={cpu} TEST_GROUPS='{groups}'"


def wine_report(path):
    # Count only printed samples within the current Wine case. The guest
    # truncates long traces. Its baseline verdict decides what is worse.
    failures = Counter()
    verdicts = Counter()
    details = []
    result = ""
    for line in lines(path):
        if re.match(r"WINETEST: \S+_T\.EXE ", line):
            failures.clear()
        elif line.startswith(("WINETEST: FAIL", "WINETEST: PASS")):
            result = line
        elif line.startswith("WINETEST: ") and ("does not start" in line or ": cannot make " in line):
            verdicts["not started"] += 1
            if len(details) < 16:
                details.append(line)
        elif line.startswith("WINETEST: ") and line.endswith((": WORSE", ": better", ": same")):
            verdict = line.rsplit(": ", 1)[-1]
            verdicts[verdict] += 1
            if verdict == "WORSE" and len(details) < 16:
                details.append(line)
                for message, count in failures.most_common(3):
                    details.append(f"  {count}x  {message}")
        elif "Test failed:" in line:
            failures[line[:170]] += 1
    yield result or "Wine did not report a final result"
    yield "  ".join(f"{n} {v}" for v, n in sorted(verdicts.items()))
    yield from details
    if verdicts["WORSE"] or not result.startswith("WINETEST: PASS"):
        yield "tests/wine/winetest.lst  |  winetest.log  |  make winetest"


def report(logs, console, suite, cpu, groups, status):
    passed = 0
    failed = {}
    errors = []
    for line in lines(console):
        match = RUN.match(line)
        if match and match[1] == "PASS":
            passed += 1
        elif match:
            failed[match[2]] = line
        elif len(errors) < 5 and re.search(r"(^Missing: |^FAIL: |: (?:fatal )?error: |^make.*\*\*\*)", line):
            errors.append(line)
    yield f"CPU={cpu}  {suite or groups}  {status}"
    if passed or failed:
        yield f"Guest runs  {passed} passed, {len(failed)} failed"
    yield from errors
    for run, headline in list(failed.items())[:8]:
        yield ""
        yield headline
        yield from describe_run(run, logs, suite, cpu, groups)
    wine = logs / "winetest.log"
    if wine.is_file():
        yield ""
        yield from wine_report(wine)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", type=Path)
    parser.add_argument("console", type=Path)
    parser.add_argument("--cpu", required=True)
    parser.add_argument("--suite", default="")
    parser.add_argument("--groups", default="main")
    parser.add_argument("--status", required=True)
    args = parser.parse_args()
    print("### Build and guest tests\n")
    # Indent untrusted guest text as a Markdown code block.
    for line in report(**vars(args)):
        print("    " + "".join(c for c in line[:220] if c.isprintable()))


if __name__ == "__main__":
    main()
