# SPDX-License-Identifier: GPL-2.0-or-later
"""Check the stock G10a VXDWAIT client on one isolated win98rw boot."""


def check_guest(text: str, peer: bool) -> str:
    """Expect the caller to have validated and removed any inline V15 trace."""
    if "panic:" in text.lower() or "watchdog:" in text.lower():
        raise ValueError("VXDWAIT guest failure")

    # G10a done also passes when the timer wins. Require both the order
    # of the driver's port writes and the counters read back after join.
    # In the untouched kernel even the losing peer runs only after R.
    order, source = ("WGPR", "peer") if peer else ("WGTRP", "timer")
    expected = [
        "G10a open",
        "vxdldr: WAITVXD  (WAITVXD) loaded, id 0",
        "G10a event WTR source=timer signals=1 returns=1",
        f"G10a thread {order} source={source} signals=1 returns=1",
        "vxdldr: WAITVXD  unloaded",
        "G10a done",
        "dpmi: client exits with code 0",
        "ALL TESTS DONE",
    ]
    markers = ("G10a", "vxdldr: WAITVXD", "dpmi: client exits", "ALL TESTS DONE")
    actual = [line for line in text.splitlines() if any(m in line for m in markers)]
    if actual != expected:
        raise ValueError(f"expected VXDWAIT {order} and clean exit, saw {actual!r}")
    return order
