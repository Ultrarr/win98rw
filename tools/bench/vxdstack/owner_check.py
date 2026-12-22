# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate VOTEST: caller state after a wait and page faults in parked calls."""
import argparse
import json
from pathlib import Path
import re

# One page less the header and the two sentinels.
STACK_ROOM = 4096 - 192 - 2 * 64
MODES = {"rw": range(5), "control": range(1), "se": range(1, 2)}

# What the guest and the driver print, in order. {ok N} is a call that
# returned its data, {bad N} one that ended with an exception. The VOF
# and VCK lines come from the queue kernel only.
TRACE = {
    0: ["VOF call=1 early=1 kernel=1 held=0 pending=0", "{bad c0 1 op1}", "{here}",
        "VCK parked=0 resumed=0 forced=0 pages=1 faults=1"],
    1: ["aW1aG1aW2aG2bW1bG1bW2bG2aPaR1bPbR1bPbR2aPaR2", "{ok c1 1}", "{ok c1 2}",
        "VCK parked=2 resumed=2 forced=0 pages=2 faults=0 peers=1 waiting=0", "VO exit=29",
        "{ok c2 1}", "{ok c2 2}",
        "VCK parked=2 resumed=2 forced=0 pages=2 faults=0", "VO exit=2a"],
    2: ["aW1aG1aW2aG2", "VOF call=3 early=1 kernel=1 held=2 pending=0", "{here}", "aPaPaR1",
        "VOF call=1 early=0 kernel=1 held=1 pending=1", "aR2",
        "{bad c1 1 op2}", "{ok c1 2}", "{bad c1 3 op1}",
        "VCK parked=2 resumed=2 forced=0 pages=3 faults=2", "VO exit=29"],
    3: ["aW1aG1aW2aG2aPaR1", "VOF call=1 early=0 kernel=0 held=1 pending=0", "aPaR2",
        "{bad c1 1 op3}", "{ok c1 2}",
        "VCK parked=2 resumed=2 forced=0 pages=2 faults=1", "VO exit=29"],
    4: ["aW1aG1aW2aG2aW3aG3aPaPaPaR1", "VOF call=1 early=0 kernel=1 held=2 pending=2", "aR2aR3",
        "VOF call=3 early=0 kernel=0 held=0 pending=0",
        "VCK parked=3 resumed=3 forced=3 pages=3 faults=2", "VO exit=4d"],
}
DRIVERS = {0: ["OWNRVXD"], 1: ["OWNRVXD", "OWNRVXB"], 2: ["OWNRVXD"], 3: ["OWNRVXD"], 4: ["OWNRVXD"]}
FAULTS = {0: 2, 1: 0, 2: 3, 3: 1, 4: 0}     # exceptions given to a client


def require(ok, why):
    if not ok:
        raise ValueError(why)


def expected(item, mode):
    """The regular expression for one entry of TRACE."""
    call = re.fullmatch(r"\{(ok|bad) c(\d) (\d)(?: op(\d))?\}", item)
    if call and call[1] == "ok":
        return (rf"VO c={call[2]} id={call[3]} op=0 err=0 got=40 mask=0 in=([1-9a-f][0-9a-f]*) "
                r"cr3=([1-9a-f][0-9a-f]*) fl=(?:0|200),(?:0|200) data=0 ctx=0")
    if call:
        return rf"VO c={call[2]} id={call[3]} op={call[4]} exc=c0000005 at=0 data=0 ctx=0"
    if item == "{here}":
        return "VO here exc=c0000005 at=0 ctx=0"
    if item.startswith("VCK "):
        item = re.sub(r"pages=(\d+)", r"pages=\1,\1 depth=([1-9][0-9]*)", item.replace("VCK ", "VCK held=0 "))
    return item


def check_round(number, body, mode):
    why = f"{mode} round {number}"
    row = dict(round=number)
    if mode != "se":
        for name in DRIVERS[number]:
            load = (rf"le: {name}\.VXD: 1 objects, [0-9]+ fixups, DDB at ([0-9a-f]{{8}})\n"
                    r"le:   object 1 at \1, [1-9][0-9]* bytes, flags 2047\n"
                    rf"vxdldr: {name}  \({name}\) loaded, id 0\n")
            unload = rf"vxdldr: {name}  unloaded\n"
            first, last = re.search(load, body), re.search(unload, body)
            require(first and last and first.end() <= last.start(), f"{why} {name} load or unload")
            body, loads = re.subn(load, "", body)
            body, unloads = re.subn(unload, "", body)
            require(loads == unloads == 1, f"{why} {name} loaded more than once")
        body, launches = re.subn(r"CreateProcess: \S+ /VOC\d\d -> started\n", "", body)
        require(launches == (len(DRIVERS[number]) if number else 0), why + " child processes")
        body, faults = re.subn(r"dpmi: bad client memory at [0-9a-f]{8} \(written by the host at "
                               r"[0-9a-f]{8}, for the client at [0-9a-f:]+\)\n", "", body)
        require(faults == FAULTS[number], why + " exceptions")
        row["exceptions"] = faults
    items = [item for item in TRACE[number] if mode == "rw" or not item.startswith(("VOF", "VCK"))]
    lines = [line for line in body.split("\n") if line]
    calls, depths = [], []
    # The driver's marks have no line end of their own.
    text = "\n".join(lines) + "\n"
    for item in items:
        match = re.match(expected(item, mode) + r"\n?", text)
        require(match, f"{why} expected {item}, found {text[:80]!r}")
        text = text[match.end():]
        if item.startswith("{ok"):
            calls.append(match.groups())
        elif item.startswith("VCK"):
            depths.append(int(match[1]))
    require(not text.strip(), f"{why} unexpected {text[:80]!r}")
    row["trace"] = [item for item in items if re.match(r"[ab][WGPR]", item)]
    if number == 1:
        # Both children must hold the same addresses, or a call that came
        # back in the wrong process would go unnoticed.
        require([c[0] for c in calls[:2]] == [c[0] for c in calls[2:]], why + " buffer addresses differ")
        row["same_addresses"] = True
    if mode == "rw":
        require(depths and max(depths) <= STACK_ROOM, why + " stack depth")
        row["depth"] = max(depths)
    return row


def check(text, mode):
    require(mode in MODES, "invalid boot type")
    rounds = MODES[mode]
    prefix, start, body = text.replace("\r\n", "\n").partition(f"VO r={rounds[0]}\n")
    require(start and (not prefix or prefix.endswith("\n")), mode + " missing start")
    require(not re.search(r"panic:|watchdog:|RESULT: FAIL|V[BCDLPX] |VQS? |G10a |DIOCTEST:|VCK|VO|"
                          r"OWNRVX|dpmi: client exits|ALL TESTS DONE", prefix, re.I),
            mode + " guest failure or mixed tests")
    tail = "VO DONE\n"
    if mode != "se":
        tail += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    require(body.endswith(tail), mode + " completion or exit")
    chunks = re.split(r"(?m)^VO r=(\d)\n", start + body[:-len(tail)])[1:]
    require([int(n) for n in chunks[::2]] == list(rounds), mode + " missing or duplicate rounds")
    return dict(mode=mode, rounds=[check_round(n, chunk, mode) for n, chunk in zip(rounds, chunks[1::2])])


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=list(MODES))
    parser.add_argument("log", type=Path)
    parser.add_argument("--reference", type=Path, metavar="SE.log",
                        help="compare round 1 with a boot of se/VOTEST.EXE on Windows 98 SE")
    args = parser.parse_args(argv)
    try:
        result = check(args.log.read_bytes().decode("latin1"), args.mode)
        if args.reference:
            require(args.mode == "rw", "only rw has a reference")
            ref = check(args.reference.read_bytes().decode("latin1"), "se")
            require(result["rounds"][1]["trace"] == ref["rounds"][0]["trace"], "SE event order mismatch")
            result["reference"] = "exact order match"
    except (OSError, ValueError) as exc:
        raise SystemExit(f"VO FAIL {exc}") from exc
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
