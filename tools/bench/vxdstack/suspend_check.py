# SPDX-License-Identifier: GPL-2.0-or-later
"""Check VCTEST rounds 7 and 8 with the child controller suspended."""
import argparse
import json
from pathlib import Path
import re


def require(ok, why):
    if not ok:
        raise ValueError(why)


def check_round(line, mode, number):
    why = f"{mode} round {number}"
    row = dict(round=number, waiters=1, suspend=0, term=1, wait=258, code=77,
               check=0, final=0, thread=0xffffffff, user_returns=0, order="1")
    if mode == "rw":
        load = (r"(?<=O)le: EXITVXD\.VXD: 1 objects, [0-9]+ fixups, DDB at (?P<base>[0-9a-f]{8})\n"
                r"le:   object 1 at (?P=base), [1-9][0-9]* bytes, flags 2047\n"
                r"vxdldr: EXITVXD  \(EXITVXD\) loaded, id 0\n(?=I)")
        launch = rf'(?<=Y)CreateProcess: "C:\\VCTEST\.EXE" /VCCHILD{number} -> started\n(?=O)'
        unload = r"(?<=U)vxdldr: EXITVXD  unloaded\n(?=K)"
        for pattern, event in ((load, "load"), (launch, "launch"), (unload, "unload")):
            line, count = re.subn(pattern, "", line)
            require(count == 1, why + " " + event)
        # resumed counts the waiter's VxD stack return. The controller
        # was suspended at acceptance. The parent never calls ResumeThread.
        active = " active=1" if number == 8 else ""
        counters = (r"(?<=PR1)\nVCK held=0 parked=1 resumed=1 forced=1 pages=1,1 "
                    r"depth=([1-9][0-9]{0,3})" + active + r" suspended=1\n(?=C check=)")
        match = re.search(counters, line)
        require(match, why + " counters")
        depth = int(match[1])
        require(depth < 4096 - 320, why + " stack depth")
        row.update(held=0, parked=1, resumed=1, forced=1, pages=[1, 1], depth=depth, suspended=1)
        if number == 8:
            row["active"] = 1
        line = line[:match.start()] + line[match.end():]
    prefix = f"VC r={number} "
    active = "A" if number == 8 else ""
    trace = (f"OIYODW1G1!{active} suspend=0Z term=1 wait=258 code=77"
             "PR1C check=0 final=0 code=77 tcode=4294967295LCUK")
    require(line == prefix + trace + "\n", why + " unexpected event order or result")
    row["trace"] = trace
    return row


def primary_round(line, mode, n, old):
    if mode == "rw":
        launch = f'CreateProcess: "C:\\VCTEST.EXE" /PRIMARY{n} -> started\n'
        require(line.count("Y" + launch + "T") == 1, "primary launch")
        line = line.replace(launch, "")
    process = 37 if n == 1 else 58
    retained = "" if n == 1 else f" old={old}"
    head = f"VC primary={n} YT{retained} suspend=0 wait=258 resume=1 process={process} thread="
    match = re.fullmatch(re.escape(head) + r"(0|[1-9][0-9]{0,9})\n", line)
    require(match, "primary wait or handle lifetime")
    code = int(match[1])
    require(code <= 0xffffffff and code != 259, "invalid primary thread result")
    require(code == (37 if n == 1 else 0xffffffff), "unexpected primary thread result")
    return dict(round=n, process=process, thread=code, retained=old, trace=line.rstrip())


def check(text, mode, primary=False):
    require(mode in ("se", "rw"), "invalid boot type")
    marker = "VC primary=" if primary else "VC r="
    prefix, start, body = text.replace("\r\n", "\n").partition(marker + ("1 " if primary else "7 "))
    require(start and (not prefix or prefix.endswith("\n")), mode + " missing start")
    require(not re.search(r"panic:|watchdog:|RESULT: FAIL|V[CDXLBP] |VQS? |G10a |DIOCTEST:|"
                          r"VCK|EXITVXD|resume=|dpmi: client exits|ALL TESTS DONE", prefix, re.I),
            mode + " guest failure or mixed tests")
    tail = "VC DONE\n"
    if mode == "rw":
        tail += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    require(body.endswith(tail), mode + " completion or exit")
    chunks = re.split(r"(?m)(?=^" + marker + ")", start + body[:-len(tail)])[1:]
    require(len(chunks) == 2, mode + " missing or duplicate rounds")
    if primary:
        first = primary_round(chunks[0], mode, 1, None)
        rows = [first, primary_round(chunks[1], mode, 2, first["thread"])]
    else:
        rows = [check_round(line, mode, n) for n, line in enumerate(chunks, 7)]
    return dict(mode=mode, rounds=rows, traces=[row["trace"] for row in rows])


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["se", "rw"])
    parser.add_argument("log", type=Path)
    parser.add_argument("--reference", type=Path, metavar="SE.log")
    parser.add_argument("--primary", action="store_true", help="check ordinary primary handle lifetime")
    args = parser.parse_args(argv)
    try:
        result = check(args.log.read_bytes().decode("latin1"), args.mode, args.primary)
        if args.reference:
            require(not args.reference.samefile(args.log), "reference must be a different boot")
            ref = check(args.reference.read_bytes().decode("latin1"), "se", args.primary)
            require(result["traces"] == ref["traces"], "SE event order mismatch")
            result["reference"] = dict(traces=ref["traces"], exact_order_match=True, differences=[])
    except (OSError, ValueError) as exc:
        raise SystemExit(f"VC FAIL {exc}") from exc
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
