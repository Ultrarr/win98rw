# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate a VCTEST boot and compare equal-priority returns with Windows 98 SE."""
import re

from vxdlog import RW_END, STACK_ROOM, arguments, failures, read_log, read_reference, report, require


LOAD = (r"(?<=O)le: EXITVXD\.VXD: 1 objects, [0-9]+ fixups, DDB at (?P<base>[0-9a-f]{8})\n"
        r"le:   object 1 at (?P=base), [1-9][0-9]* bytes, flags 2047\n"
        r"vxdldr: EXITVXD  \(EXITVXD\) loaded, id 0\n(?=I)")
UNLOAD = r"(?<=U)vxdldr: EXITVXD  unloaded\n(?=K)"
# (waiters, workers back in user code before TerminateProcess)
ROUNDS = ((1, 1), (1, 0), (3, 0), (3, 1), (1, 0))


def kernel_trace(line, row, why):
    number, n = row["round"], row["waiters"]
    forced = n - row["user_returns"]
    launch = rf'(?<=Y)CreateProcess: "C:\\VCTEST\.EXE" /VCCHILD{number} -> started\n(?=O)'
    for pattern, event in ((LOAD, "load"), (launch, "child launch"), (UNLOAD, "unload")):
        line, count = re.subn(pattern, "", line)
        require(count == 1, why + " " + event)
    # The counter record belongs to the child close, before the parent's
    # final observation. The parent must still own the driver at that point.
    # The guest's A alone cannot prove that the host intercepted the
    # controller while executing application code. Require both records.
    active = " active=1" if number == 5 else ""
    counters = (rf"\nVCK held=0 parked={n} resumed={n} forced={forced} pages={n},{n} "
                r"depth=([1-9][0-9]{0,3})" + active + r"\n(?=C )")
    match = re.search(counters, line)
    require(match, why + " missing or incorrect kernel counters")
    depth = int(match[1])
    require(depth < STACK_ROOM, why + " stack depth")
    row.update(held=0, parked=n, resumed=n, forced=forced, pages=[n, n], depth=depth)
    if number == 5:
        row["active"] = 1
    return line[:match.start()] + line[match.end():]


def check_round(line, mode, number):
    why = f"{mode} round {number}"
    n, early = (1, 0) if number == 6 else ROUNDS[number - 1]
    row = dict(round=number, waiters=n, user_returns=early, term=1, final=0, code=77)
    if mode == "rw":
        line = kernel_trace(line, row, why)
    gates = "".join(f"W{i}G{i}" for i in range(1, n + 1))
    if number == 1:
        # The worker has returned to user code before Z. The child close
        # can precede or follow the parent's logging of the successful
        # request. Neither order timestamps acceptance of that request.
        events = r"PR1XZ(?:C term=1| term=1C)"
        row["close_before_term_log"] = "ZC term=1" in line
    else:
        row["wait"] = 258
        # Round 4 lets one worker complete ahead of Z. Only the remaining
        # waits count as forced. No application return is legal after Z.
        before_kill = r"PR[123]X" if early else "A" if number == 5 else ""
        events = before_kill + "Z term=1 wait=258 code=77"
        if n == 3:
            # After two returns the process must still be unsignalled.
            events += r"PR[123]" * (2 - early) + r" mid=258 code=77PR[123]C"
            row["mid"] = 258
        else:
            if number == 6:
                # The child's open holds the driver across the parent's
                # close/reopen. No U or new I is allowed before the post.
                events += r"LCOK late=258 code=77 ms=(?P<ms>[1-9][0-9]{4,5})"
                row["late"] = 258
            events += "PR1C"
    prefix = f"VC r={number} "
    match = re.fullmatch(prefix + "OIYOD" + gates + "!" + events + " final=0 code=77LCUK\n", line)
    require(match, why + " unexpected order or result")
    if number == 6:
        row["ms"] = int(match["ms"])
        require(31000 <= row["ms"] <= 120000, why + " late signal interval")
    trace = line[len(prefix):-1]
    order = "".join(re.findall(r"R([123])", trace))
    require(sorted(order) == list("123"[:n]), why + " missing or duplicate waiter")
    if mode == "rw":
        require(order == "123"[:n], why + " equal-priority FIFO")
    row.update(order=order, trace=trace)
    return row


def check(text, mode, late=False):
    require(mode in ("rw", "se"), "invalid boot type")
    text = text.replace("\r\n", "\n")
    require(not re.search(r"panic:|watchdog:|VC FAIL|RESULT: FAIL|V[XLBP] |VQS? |G10a |DIOCTEST:", text, re.I),
            mode + " guest failure or mixed tests")
    first, count = (6, 1) if late else (1, len(ROUNDS))
    prefix, start, body = text.partition(f"VC r={first} ")
    require(start and (not prefix or prefix.endswith("\n")) and
            not re.search(r"VC |VCK|EXITVXD|dpmi: client exits|ALL TESTS DONE", prefix),
            mode + " missing or duplicate start")
    tail = "VC DONE\n"
    if mode == "rw":
        tail += RW_END
    require(body.endswith(tail), mode + " completion or exit")
    chunks = re.split(r"(?m)(?=^VC r=)", start + body[:-len(tail)])[1:]
    require(len(chunks) == count, mode + " missing or duplicate rounds")
    rows = [check_round(chunk, mode, i) for i, chunk in enumerate(chunks, first)]
    return dict(mode=mode, traces=[r["trace"] for r in rows], rounds=rows)


def main(argv=None):
    parser = arguments(__doc__)
    parser.add_argument("--late", action="store_true", help="require only the delayed post in round 6")
    args = parser.parse_args(argv)
    with failures("VC"):
        result = check(read_log(args.log), args.mode, args.late)
        if args.reference:
            ref = check(read_reference(args), "se", args.late)
            differences = [dict(round=a["round"], observed=a["order"], reference=b["order"])
                           for a, b in zip(result["rounds"], ref["rounds"])
                           if a["order"] != b["order"]]
            same_returns = not differences
            if not args.late:
                key = "close_before_term_log"
                observed, expected = result["rounds"][0][key], ref["rounds"][0][key]
                if observed != expected:
                    differences.insert(0, dict(round=1, field=key, observed=observed, reference=expected))
            result["reference"] = dict(traces=ref["traces"], differences=differences,
                                       return_order_match=same_returns,
                                       exact_order_match=same_returns if args.late else result["traces"] == ref["traces"])
            if args.late:
                # A different clock reading does not change event order.
                result["reference"]["ms"] = ref["rounds"][0]["ms"]
    report(result)


if __name__ == "__main__":
    main()
