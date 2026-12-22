# SPDX-License-Identifier: GPL-2.0-or-later
"""Boot VTTEST with TAILVXD on a copy of a disk and slow that disk down while it asks.

Usage: tail_run.py rw OUT --disk build/test.img --files build/vxdstack/queue [--ram 8] [--lost]
       tail_run.py se OUT --disk SE.img --files build/vxdstack/queue [--lost]
The log is OUT/guest.log. win98rw volumes get a read-only FAT check.
"""
import argparse
import hashlib
import json
from pathlib import Path
import socket
import subprocess
import time

RATE = 131072                       # bytes per second between [slow] and [fast]
OFFSET = 63 * 512


def monitor(path, line):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(5)
        try:
            s.connect(str(path))
        except ConnectionRefusedError:
            return                  # the guest has just ended
        for command in (None, line):
            if command:
                s.sendall(command.encode() + b"\n")
            reply = b""
            while not reply.rstrip().endswith(b"(qemu)"):
                got = s.recv(4096)
                if not got:
                    return
                reply += got


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("mode", choices=["se", "rw"])
    parser.add_argument("out", type=Path)
    parser.add_argument("--disk", type=Path, required=True)
    parser.add_argument("--files", type=Path, required=True)
    parser.add_argument("--ram", type=int, default=20)
    parser.add_argument("--lost", action="store_true")
    parser.add_argument("--timeout", type=int, default=240)
    args = parser.parse_args()
    args.out.mkdir(parents=True)
    disk, log, mon = args.out / "guest.img", args.out / "guest.log", args.out / "monitor"
    subprocess.run(["cp", "--sparse=always", args.disk, disk], check=True)
    volume = f"{disk}@@{OFFSET}"
    client = args.files / ("lost/VTTEST.EXE" if args.lost else "VTTEST.EXE")
    copies = [(args.files / "TAILVXD.VXD", "::/TAILVXD.VXD")]
    data = args.out / "VTDATA.BIN"
    data.write_bytes(bytes(range(256)) * 4096 * 12)
    copies.append((data, "::/VTDATA.BIN"))
    if args.mode == "rw":
        start = args.out / "AUTOEXEC.BAT"
        again = ["W32RUN VTTEST /AGAIN"] if args.lost else []
        start.write_bytes("".join(line + "\r\n" for line in
                          ["@ECHO OFF", "W98RW /T TESTVXD.VXD", "W32RUN VTTEST /T", *again, "DONE"]).encode())
        copies += [(client, "::/VTTEST.EXE"), (start, "::/AUTOEXEC.BAT"),
                   (args.files / "W98RW.SYS", "::/W98RW.SYS"), (args.files / "KERNEL32.DLL", "::/KERNEL32.DLL")]
    else:
        copies.append((client, "::/WINDOWS/START MENU/PROGRAMS/STARTUP/VTTEST.EXE"))
    for source, target in copies:
        subprocess.run(["mcopy", "-o", "-i", volume, source, target], check=True)
    hashes = {str(target)[3:]: hashlib.sha256(source.read_bytes()).hexdigest() for source, target in copies}
    data.unlink()
    command = ["qemu-system-i386", "-cpu", "486", "-m", str(args.ram), "-accel", "tcg,tb-size=16",
               "-vga", "cirrus", "-display", "none", "-no-reboot", "-nic", "none", "-serial", "null",
               "-serial", "null", "-boot", "c", "-rtc", "base=2026-01-15T12:00:00",
               "-monitor", f"unix:{mon},server,nowait", "-debugcon", f"file:{log}",
               "-device", "isa-debug-exit,iobase=0xf4,iosize=0x01",
               "-drive", f"file={disk},format=raw,if=ide,index=0"]
    begin = time.monotonic()
    guest = subprocess.Popen(command)
    seen, slow, ended, stop = 0, False, None, None
    while guest.poll() is None:
        time.sleep(0.1)
        text = log.read_bytes() if log.exists() else b""
        want = text.count(b"[slow]") > text.count(b"[fast]")
        if want != slow:
            monitor(mon, f"block_set_io_throttle ide0-hd0 {RATE if want else 0} 0 0 0 0 0")
            slow = want
        if stop is None and (b"VT DONE" in text or b"VT FAIL" in text) and args.mode == "se":
            stop = time.monotonic() + 1
        if b"VT HELD" in text and seen == 0:
            seen = time.monotonic()
        if (stop and time.monotonic() > stop) or time.monotonic() - begin > args.timeout:
            ended = "stopped" if stop else "timeout"
            monitor(mon, f"screendump {args.out / 'screen.ppm'}")
            monitor(mon, "quit")
            break
    status = guest.wait()
    result = dict(mode=args.mode, ram_mib=args.ram, lost=args.lost, seconds=round(time.monotonic() - begin),
                  ended=ended or "guest", status=status, sha256=hashes)
    if seen and args.mode == "se":
        result["restart_seconds"] = None if ended else round(time.monotonic() - seen)
    if args.mode == "rw":
        partition = args.out / "c.img"
        with disk.open("rb") as source, partition.open("wb") as target:
            source.seek(OFFSET)
            while block := source.read(1 << 20):
                target.write(block)
        check = subprocess.run(["fsck.fat", "-n", partition], capture_output=True, text=True)
        (args.out / "fsck.txt").write_text(check.stdout + check.stderr)
        result["fsck_exit"] = check.returncode
        partition.unlink()
    disk.unlink()
    (args.out / "run.json").write_text(json.dumps(result, indent=1) + "\n")
    print(json.dumps({k: v for k, v in result.items() if k != "sha256"}))


if __name__ == "__main__":
    main()
