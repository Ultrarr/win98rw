#!/usr/bin/env python3
"""Checks the kernel's log file (C:\\W98RW.LOG, kernel/klog.c) a test run
left on its disk against the log of QEMU's debug console: the file starts
with its header, holds the kernel's lines in the same order (CR LF line ends), up to the
last end of a Win32 program before the run ended, and ends with the end
marker followed by spaces.
Usage: klogcheck.py W98RW.LOG debugcon.log"""
import sys

HEADER = b"----- win98rw kernel log -----\r\n"
END = b"----- end of log -----\r\n"


def main():
    data = open(sys.argv[1], "rb").read()
    con = open(sys.argv[2], "rb").read()
    if not data.startswith(HEADER):
        sys.exit("klogcheck: the header is missing")
    end = data.find(END)
    if end < 0:
        sys.exit("klogcheck: the end marker is missing")
    if data[end + len(END):].strip(b" "):
        sys.exit("klogcheck: something other than spaces after the end marker")
    lines = data[len(HEADER):end].split(b"\r\n")
    lines.pop()                     # empty: the text ends with a line end
    con_lines = con.replace(b"\r\n", b"\n").split(b"\n")
    # the console also has what the DOS loader and DOS programs write to
    # port E9h themselves: the file's lines are found there in order
    i = 0
    for n, line in enumerate(lines):
        last = n == len(lines) - 1    # may be cut short by the end marker
        while i < len(con_lines) and not (con_lines[i] == line or (last and con_lines[i].startswith(line))):
            i += 1
        if i == len(con_lines):
            sys.exit("klogcheck: line %d of the file is not on the debug console: %r" % (n + 1, line[:80]))
        i += 1
    ends = lambda ls: sum(1 for l in ls if l.startswith(b"dpmi: client exits"))
    if ends(lines) != ends(con_lines):
        sys.exit("klogcheck: %d ends of programs in the file, %d on the debug console" % (ends(lines), ends(con_lines)))
    print("klogcheck: %s holds %d lines of the log, the end marker, ok" % (sys.argv[1].rsplit("/", 1)[-1], len(lines)))


main()
