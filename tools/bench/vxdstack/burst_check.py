# SPDX-License-Identifier: GPL-2.0-or-later
"""Check one four-round BURSTVXD boot and optionally compare the orders to SE."""
import re

from vxdlog import STACK_ROOM, arguments, failures, read_log, read_reference, report, require


LOAD = "vxdldr: BURSTVXD (BURSTVXD) loaded, id 0"
UNLOAD = "vxdldr: BURSTVXD unloaded"
EXIT = ["dpmi: client exits with code 0", "ALL TESTS DONE"]


def check_round(line, mode, number):
    cancelled = int(number == 3)
    timer = int(number == 2)
    irq = 3 * timer
    suffix = ""
    if cancelled:
        # TerminateThread has published the exit code but the victim
        # still needs a token. Waiter 1 must remain blocked until post 3.
        trace = (r" term=1 wait=258 code=77 PPR([23])R([23])"
                 r" mid=0 victim=0 first=258 PR(1)")
        suffix = " mask=5 final=0 code=77"
    else:
        trace = ("NT" if timer else "") + r"PPPR([123])R([123])R([123])"
    kernel = ""
    if mode == "rw":
        kernel = (rf"\nVBK peak=3 parked=3 posts=3 irq={irq} resumed=3 "
                  rf"cancelled={cancelled} held=0 pages=3,3 depth=(?P<depth>[1-9][0-9]{{0,3}})\n")
    row = re.fullmatch(
        rf"VB r={number} W1G1W2G2W3G3{trace}{kernel}"
        rf" joined=3 gates=3 posts=3 returns=3 order=(?P<order>[123]{{3}})"
        rf" noise={timer} timers={timer}{suffix}", line)
    why = f"{mode} round {number}"
    require(row, why + " malformed trace, burst or counters")
    order = row["order"]
    require(order == "".join(row.group(1, 2, 3)) and sorted(order) == list("123"),
            why + " wrong or duplicate waiter IDs")
    result = dict(round=number, joined=3, gates=3, posts=3, returns=3, order=order,
                  noise=timer, timers=timer)
    if cancelled:
        result.update(term=1, wait=258, code=77, mid=0, victim=0, first=258, mask=5, final=0)
    if mode == "rw":
        # SE is the observation. The lab has fixed priorities L,H,N.
        require(order == "231", why + " priority order")
        depth = int(row["depth"])
        # One page minus the 192-byte header and two 64-byte sentinels.
        require(depth < STACK_ROOM, why + " stack depth")
        result.update(peak=3, parked=3, irq=irq, resumed=3, cancelled=cancelled,
                      held=0, pages=[3, 3], depth=depth)
    return result


def check(text, mode):
    require(mode in ("rw", "se"), "invalid boot type")
    text = text.replace("\r\n", "\n")
    require(not re.search(r"panic:|watchdog:|VB FAIL", text, re.I), mode + " guest failure")
    markers = ("VB ", "VBK", "vxdldr: BURSTVXD", "dpmi: client exits", "ALL TESTS DONE",
               "VQ ", "VQK", "VQS ", "G10a ", "DIOCTEST:")
    lines = [s for s in text.splitlines() if any(m in s for m in markers) or s.startswith(" joined=")]
    rw = mode == "rw"
    tail = [UNLOAD, "VB DONE", *EXIT] if rw else ["VB DONE"]
    require(lines[-len(tail):] == tail, mode + " missing unload, completion or exit")
    lines = lines[:-len(tail)]
    if rw:
        require(lines[:1] == [LOAD], "rw driver load")
        lines = lines[1:]
    width = 3 if rw else 1
    require(len(lines) == 4 * width, mode + " missing or duplicate records")
    rounds = []
    for i in range(4):
        # Code 5 inserts exactly one kernel record between the driver's
        # last R and the client's summary. Never stitch interrupted lines.
        line = "\n".join(lines[i * width:(i + 1) * width])
        require(line in text, f"{mode} interrupted round {i + 1}")
        rounds.append(check_round(line, mode, i + 1))
    return dict(mode=mode, orders=[r["order"] for r in rounds], rounds=rounds)


def main(argv=None):
    parser = arguments(__doc__)
    parser.add_argument("--exact-order", action="store_true",
                        help="require identical return permutations in the SE reference")
    args = parser.parse_args(argv)
    if args.exact_order and not args.reference:
        parser.error("--exact-order requires --reference")
    with failures("VB"):
        result = check(read_log(args.log), args.mode)
        if args.reference:
            ref = check(read_reference(args), "se")
            # After several deferred posts SE can run the released threads
            # in different orders. The third round still verifies both
            # initial returns and the blocked first waiter before post 3.
            differences = [dict(round=i, observed=a, reference=b)
                           for i, (a, b) in enumerate(zip(result["orders"], ref["orders"]), 1)
                           if a != b]
            result["reference"] = dict(orders=ref["orders"], exact_order_match=not differences,
                                       differences=differences)
            require(not args.exact_order or not differences, f"return orders differ from SE: {differences}")
    report(result)


if __name__ == "__main__":
    main()
