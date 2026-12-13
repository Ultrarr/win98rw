#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check host DRVINST's best display matches on private QuickInstall indexes."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

# PCI probes use zero subsystem and revision values and the VGA class.
# The two expected columns are BASE+EXTRA, then the same with three SE INFs.
CASES = [
    ("PNP0914", None, "dxcirrus.inf"),
    ("1013:0038", "vbemp.inf", "dxcirrus.inf"),
    ("102C:00E0", "vbemp.inf", "dxchips.inf"),
    ("102C:00C0", "vbemp.inf", "vbemp.inf"),
    ("10C8:0005", "vbemp.inf", "vbemp.inf"),
    ("5333:8901", "vbemp.inf", "dxs3.inf"),
    ("1013:00D6", "546x.inf", "546x.inf"),
    ("1002:4C4D", "atii9xae.inf", "atii9xae.inf"),
    ("121A:0005", "voodoo3.inf", "voodoo3.inf"),
    ("10DE:0110", "nvagp.inf", "nvagp.inf"),
]


def probe(drvinst, pack, windir, device):
    hw = f"PCI:{device}:0:0:030000" if ":" in device else device
    result = subprocess.run(
        [drvinst, "/F", "/D", windir, "/H", hw, pack],
        check=True, stdout=subprocess.PIPE, encoding="latin1",
    )
    # /F marks the best candidate with an asterisk. Ignore descriptions,
    # which may be localized, and compare both the file and the matched ID.
    for line in result.stdout.splitlines():
        if line == "  no driver in the pack":
            return None, None
        if line.startswith("  * "):
            m = re.search(r"\[display\] .*[/\\]([^/\\]+\.inf), (\S+) \(rank ", line, re.I)
            if m:
                return m[1].lower(), m[2].upper()
    raise ValueError(f"unexpected DRVINST output for {device}\n{result.stdout}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pack", type=Path, help="directory with DRVINDEX.TXT")
    parser.add_argument("--drvinst", default="build/host/drvinst", type=Path)
    parser.add_argument("--with-se", action="store_true",
                        help="expect DXCIRRUS, DXCHIPS and DXS3 in the index too")
    args = parser.parse_args()
    if not (args.pack / "DRVINDEX.TXT").is_file():
        parser.error("build the pack index first with DRVINST /X")
    failed = 0
    with tempfile.TemporaryDirectory() as windir:
        for device, packs, local in CASES:
            name = local if args.with_se else packs
            if name is None:
                hwid = None
            elif name == "vbemp.inf":
                hwid = r"PCI\CC_0300"
            elif ":" in device:
                vendor, chip = device.split(":")
                hwid = f"PCI\\VEN_{vendor}&DEV_{chip}"
            else:
                hwid = "*" + device
            chosen = probe(args.drvinst.resolve(), args.pack.resolve(), windir, device)
            ok = chosen == (name, hwid)
            print(f"{device:10} {chosen[0] or '-':15} {chosen[1] or '-'}",
                  "" if ok else f"expected {name} {hwid}")
            failed += not ok
    return int(failed != 0)


if __name__ == "__main__":
    raise SystemExit(main())
