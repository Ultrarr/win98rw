# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate VDTEST with two live VxD waits, optionally leaving the first held."""
import argparse
import json
from pathlib import Path
import re


def require(ok, why):
    if not ok:
        raise ValueError(why)


# One page less the header and the two sentinels.
STACK_ROOM = 4096 - 192 - 2 * 64


def kernel_trace(body, children):
    bases = set()
    for child in children:
        i, name = child["id"], child["driver"]
        load = (rf"(?<=O)le: {name}\.VXD: 1 objects, [0-9]+ fixups, DDB at (?P<base>[0-9a-f]{{8}})\n"
                r"le:   object 1 at (?P=base), [1-9][0-9]* bytes, flags 2047\n"
                rf"vxdldr: {name}  \({name}\) loaded, id 0\n"
                rf'IYCreateProcess: "C:\\VDTEST\.EXE" /VDCHILD{i} -> started\n(?=ODW{i})')
        m = re.search(load, body)
        require(m and m["base"] not in bases, f"rw child {i} load or launch")
        bases.add(m["base"])
        body = body[:m.start()] + "IY" + body[m.end():]
        if "final" not in child:
            continue
        # The second child must finish with the first still blocked.
        peers = " peers=1 waiting=1" if i == 2 else ""
        # The depth depends on the compiler of the lab kernel.
        depth = re.search(r"\nVCK held=0 parked=1 resumed=1 forced=1 pages=1,1 "
                          rf"depth=([1-9][0-9]*){peers}\n", body)
        require(depth and int(depth[1]) <= STACK_ROOM, f"rw child {i} counters or unload")
        counters = depth[0]
        close = f"PR{i}{counters}C final{i}="
        unload = f"L{i}CUvxdldr: {name}  unloaded\nK"
        require(body.count(close) == body.count(unload) == 1, f"rw child {i} counters or unload")
        body = body.replace(close, f"PR{i}C final{i}=").replace(unload, f"L{i}CUK")
        child.update(held=0, parked=1, resumed=1, forced=1, pages=[1, 1], depth=int(depth[1]))
        if i == 2:
            child.update(peers=1, waiting=1)
    return body


def check(text, mode, lost=False):
    require(mode in ("rw", "se"), "invalid boot type")
    prefix, start, body = text.replace("\r\n", "\n").partition("VD ")
    require(start and (not prefix or prefix.endswith("\n")), mode + " missing start")
    require(not re.search(r"panic:|watchdog:|RESULT: FAIL|V[CXLBP] |VQS? |G10a |DIOCTEST:|"
                          r"VCK|EXITVX[DB]|VDTEST|dpmi: client exits|ALL TESTS DONE", prefix, re.I),
            mode + " guest failure or mixed tests")
    children = [dict(id=1, driver="EXITVXD", term=1, wait=258, code=77, mid=258),
                dict(id=2, driver="EXITVXB", term=1, wait=258, code=78, final=0)]
    if lost:
        children[0]["late"] = 258
    else:
        children[0]["final"] = 0
    if mode == "rw":
        body = kernel_trace(body, children)
    # A lost post is observed by stopping the VM from outside. Any return,
    # unload or guest exit after HELD invalidates the observation.
    tail = "\nVD HELD\n" if lost else "\nVD DONE\n"
    if mode == "rw" and not lost:
        tail += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    require(body.endswith(tail), mode + " completion or exit")
    trace = body[:-len(tail)]
    events = ("OIYODW1G1!OIYODW2G2!Z1 term=1Z2 term=1 wait1=258 code=77 wait2=258 code=78"
              "PR2C final2=0 code=78L2CUK mid1=258 code=77")
    events += r" late1=258 code=77 ms=([1-9][0-9]{4,5})" if lost else "PR1C final1=0 code=77L1CUK"
    match = re.fullmatch(events, trace)
    require(match, mode + " unexpected event order or result")
    result = dict(mode=mode, lost=lost, traces=[trace], children=children,
                  order="2" if lost else "21", user_returns=0)
    if lost:
        result["ms"] = int(match[1])
        require(31500 < result["ms"] <= 120000, mode + " lost post observation interval")
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["se", "rw"])
    parser.add_argument("log", type=Path)
    parser.add_argument("--reference", type=Path, metavar="SE.log")
    parser.add_argument("--lost", action="store_true", help="require the held first child and no guest exit")
    args = parser.parse_args(argv)
    try:
        result = check(args.log.read_bytes().decode("latin1"), args.mode, args.lost)
        if args.reference:
            require(not args.reference.samefile(args.log), "reference must be a different boot")
            ref = check(args.reference.read_bytes().decode("latin1"), "se", args.lost)
            # Compare every event. The lost interval is the only variable field.
            actual, expected = (r["traces"][0].split(" ms=")[0] for r in (result, ref))
            require(actual == expected, "SE event order mismatch")
            result["reference"] = dict(traces=ref["traces"], exact_order_match=True, differences=[])
            if args.lost:
                result["reference"]["ms"] = ref["ms"]
    except (OSError, ValueError) as exc:
        raise SystemExit(f"VD FAIL {exc}") from exc
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
