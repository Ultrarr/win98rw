# SPDX-License-Identifier: GPL-2.0-or-later
"""The checkers of the VxD stack lab, for their tests."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import runpy
import sys
from unittest.mock import patch


LAB = Path(__file__).resolve().parents[2] / "tools/bench/vxdstack"


def load(name):
    """The names of LAB/NAME.py, which may import its neighbours."""
    with patch.object(sys, "path", [str(LAB), *sys.path]), patch.dict(sys.modules):
        return runpy.run_path(str(LAB / f"{name}.py"))


def printed(call, *args):
    """The JSON that call(*args) prints."""
    with redirect_stdout(io.StringIO()) as out:
        call(*args)
    return json.loads(out.getvalue())


def save(path, text, crlf=False):
    path.write_bytes((text.replace("\n", "\r\n") if crlf else text).encode("ascii"))
