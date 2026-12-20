# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate one LIFEVXD boot and report differences from an independent SE boot."""
import argparse
import json
from pathlib import Path
import re


LOAD = (r"(?<=O)le: LIFEVXD\.VXD: 1 objects, [0-9]+ fixups, DDB at (?P<base>[0-9a-f]{8})\n"
        r"le:   object 1 at (?P=base), (?P<size>[1-9][0-9]*) bytes, flags 2047\n"
        r"vxdldr: LIFEVXD  \(LIFEVXD\) loaded, id 0\n")
UNLOAD = r"(?<=U)vxdldr: LIFEVXD  unloaded\n"


def require(ok, why):
    if not ok:
        raise ValueError(why)


def strip_record(pattern, text, why):
    cleaned, count = re.subn(pattern, "", text)
    require(count == 1, why)
    return cleaned


def check_irq(line, irq, image, why):
    # The THRE interrupt has to reach this instance of the driver.
    # Check the relevant PIC bit without assuming states of other IRQs.
    mask = r"([0-9a-f]{2}) [0-9a-f]{2}"
    acquire = (rf"(?<=G)vpicd: IRQ {irq} virtualized, PIC mask {mask}\n"
               rf"vpicd: IRQ {irq} physically unmasked, PIC mask {mask} \(was {mask}\)\n"
               rf"vpicd: IRQ {irq} from the hardware \(1\), to ([0-9a-f]{{8}})\n(?=H)")
    release = (rf"(?<=F)vpicd: IRQ {irq} physically masked, PIC mask {mask} \(was {mask}\)\n"
               rf"vpicd: IRQ {irq} back to default behaviour\n(?=L)")
    a, b = re.search(acquire, line), re.search(release, line)
    require(a and b and a.end() <= b.start(), why + " hardware IRQ or release")
    base, handler = int(image["base"], 16), int(a[4], 16)
    require(base <= handler < base + int(image["size"]), why + " IRQ handler outside driver")
    states = [bool(int(x, 16) & (1 << irq)) for x in (*a.group(1, 2, 3), *b.group(1, 2))]
    require(states == [True, False, True, True, False], why + " IRQ mask")
    return line[:a.start()] + line[a.end():b.start()] + line[b.end():]


def kernel_trace(line, row, why, retry_unload):
    number = row["round"]
    irq = {3: 4, 4: 3}.get(number, 0)
    immediate = int(number in (1, 7))
    process = int(number == 6)
    close = int(number == 5)
    pages = 2 if number in (1, 2, 7) else 1
    if process:
        launch = r'(?<=P)CreateProcess: "C:\\VLTEST\.EXE" /VLCHILD -> started\n(?=O)'
        line = strip_record(launch, line, why + " child launch")
    # Round 5 refuses the initial unload. By default that same image
    # serves both later opens. The retry build issues a second U after R.
    if number <= 5 or retry_unload:
        image = re.search(LOAD, line)
        line = strip_record(LOAD, line, why + " load")
        if irq:
            line = check_irq(line, irq, image, why)
    if number < 5 or retry_unload:
        line = strip_record(UNLOAD + (r"(?=XJ)" if close else ""), line, why + " unload")
    before = "R" if close or process else "L"
    after = ("U" if retry_unload else "XJ") if close else "C"
    record = (rf"(?<={before})\nVLK irq={irq} immediate={immediate} process={process} close={close} "
              rf"pages={pages},{pages} depth=([1-9][0-9]{{0,3}})\n(?={after})")
    match = re.search(record, line)
    require(match, why + " missing or incorrect kernel counters")
    depth = int(match[1])
    require(depth < 4096 - 320, why + " stack depth")
    row.update(irq=irq, immediate=immediate, process=process, close=close,
               pages=[pages, pages], depth=depth)
    return line[:match.start()] + line[match.end():]


def check_round(line, mode, number, preemptible, residency, retry_unload):
    why = f"{mode} round {number}"
    row = dict(round=number)
    rw = mode == "rw"
    if rw:
        line = kernel_trace(line, row, why, retry_unload)
    if number == 6:
        row["child"] = 42
        suffix = " child=42"
        markers = "PODWGSETRCU" if retry_unload else "PODWGSETRC"
    else:
        row["exit"] = 1
        suffix = " exit=1"
        if number == 5:
            # U records a request. On SE the driver can refuse an early
            # unload while T has yet to signal the outstanding wait.
            markers = "ODWGSLCUKTRUXJ" if retry_unload else "ODWGSLCUKTRXJ"
        else:
            signal = "BRXAM" if preemptible else "BARXM"
            if number == 2:
                signal = "BAMRX"
            if number in (3, 4):
                # ERROR_NOT_SUPPORTED uses code 3 instead of hardware.
                error = 50 if not rw and line.endswith(" irq=50\n") else 0
                suffix += f" irq={error}"
                row["irq_error"] = error
                if not error:
                    signal = "HRX"
            ending = "LCK" if number == 7 and not retry_unload else "LCUK"
            markers = f"ODWG{signal}JF{ending}"
    if residency:
        # The instrumented driver counts begin calls within one image.
        # A fresh load emits I and its first session must be 1.
        session = 1 if retry_unload or number <= 5 else number - 4
        init = session == 1
        markers = markers.replace("OD", f"O{'I' if init else ''}{session}D")
        row.update(init=init, session=session)
    require(line == f"VL r={number} {markers}{suffix}\n", why + " unexpected client or driver order")
    row["trace"] = markers
    return row


def check(text, mode, preemptible=False, residency=False, retry_unload=False):
    require(mode in ("rw", "se"), "invalid boot type")
    require(not preemptible or mode == "rw", "--preemptible requires rw")
    require(not retry_unload or mode == "rw", "--retry-unload requires rw")
    text = text.replace("\r\n", "\n")
    require(not re.search(r"panic:|watchdog:|VL FAIL|VB |VQS? |G10a |DIOCTEST:", text, re.I),
            mode + " guest failure or mixed tests")
    prefix, start, body = text.partition("VL r=1 ")
    require(start and not re.search(r"VL |VLK|LIFEVXD|dpmi: client exits|ALL TESTS DONE", prefix),
            mode + " missing or duplicate start")
    tail = "VL DONE\n"
    if mode == "rw":
        tail += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    require(body.endswith(tail), mode + " completion or exit")
    chunks = re.split(r"(?m)(?=^VL r=)", start + body[:-len(tail)])[1:]
    require(len(chunks) == 7, mode + " missing or duplicate rounds")
    rows = [check_round(chunk, mode, i, preemptible, residency, retry_unload)
            for i, chunk in enumerate(chunks, 1)]
    return dict(mode=mode, traces=[row["trace"] for row in rows], rounds=rows)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["se", "rw"])
    parser.add_argument("log", type=Path)
    parser.add_argument("--reference", type=Path, metavar="SE.log")
    parser.add_argument("--preemptible", action="store_true",
                        help="require a high-priority handoff inside Signal_Semaphore")
    parser.add_argument("--residency", action="store_true",
                        help="require LIFE_RESIDENCY initializations and session counts in both logs")
    parser.add_argument("--retry-unload", action="store_true",
                        help="require the rw variant that retries the refused unload")
    args = parser.parse_args(argv)
    try:
        result = check(args.log.read_bytes().decode("latin1"), args.mode, args.preemptible,
                       args.residency, args.retry_unload)
        if args.reference:
            require(not args.reference.samefile(args.log), "reference must be a different boot")
            ref = check(args.reference.read_bytes().decode("latin1"), "se", residency=args.residency)
            differences = [dict(round=i, observed=a, reference=b)
                           for i, (a, b) in enumerate(zip(result["traces"], ref["traces"]), 1)
                           if a != b]
            result["reference"] = dict(traces=ref["traces"], exact_order_match=not differences,
                                       differences=differences)
    except (OSError, ValueError) as exc:
        raise SystemExit(f"VL FAIL {exc}") from exc
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
