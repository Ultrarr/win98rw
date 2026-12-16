# WDM layer

Follow `kernel/ntk.c` and `kernel/ntkapi.h` into `vxd/` and `ntoskrnl/`.
`hal/` forwards calls. Keep the [code origins](../docs/WDM.md#where-the-code-comes-from)
and generated ReactOS headers in mind when changing interfaces.

`make build-wdm` builds the core and the edu driver probes. Use
`make test TEST_GROUPS=video` for edu and `make test TEST_GROUPS=sound`
for kernel streaming. See [WDM tests](../docs/WDM.md#tests).
