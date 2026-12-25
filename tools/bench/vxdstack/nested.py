# SPDX-License-Identifier: GPL-2.0-or-later
"""Prepare the nested lab copies and validate the paired V14N trace."""
import re


def prepare(vmm, driver):
    service = "static void s_cur_vm(struct sregs *f) { f->ebx = handle(for_vm()); }"
    reverse = ".reverse:\n        mov     ecx, [esi + DP_cbInBuffer]"
    if vmm.count(service) != 1 or driver.count(reverse) != 1:
        raise ValueError("expected one Get_Cur_VM_Handle and one DIOCTEST reverse entry")
    vmm = vmm.replace(service, """static void s_cur_vm(struct sregs *f)
{
    extern void v14_nested_service(struct sregs *);
    if (f->eax == 0x4E343156u)
        v14_nested_service(f);
    f->ebx = handle(for_vm());
}""")
    # The same call site is reached twice, once per live driver invocation.
    # Preserve even the flags and expose the saved register frame via EDX.
    driver = driver.replace(reverse, """.reverse:
        pushfd
        pushad
        cmp     dword [esi + DP_cbInBuffer], 6
        jne     .v14skip
        cmp     dword [esi + DP_cbOutBuffer], 16
        jne     .v14skip
        mov     eax, 0x4E343156         ; V14N
        mov     edx, esp
        VxDCall VMM_ID, 1
.v14skip:
        popad
        popfd
        mov     ecx, [esi + DP_cbInBuffer]""")
    return vmm, driver


def check(lines, base, client, phys, free, low, high, validate_slots, require):
    """Match one child dispatch against the first outer call and return."""
    require(len(lines) == 2, "missing or extra nested records")
    addr = r"([0-9a-fA-F]{8})"
    row = re.fullmatch(
        f"V14N outer={addr} inner={addr} old={addr} back={addr} client={addr} "
        f"params={addr} countptr={addr} regs={addr} depth=([1-9][0-9]{{0,4}})", lines[0])
    require(row, "bad nested call")
    outer, inner, old, back, frame, params, countptr, regs = [int(s, 16) for s in row.groups()[:-1]]
    depth = int(row.group(9))
    require(outer == base and frame == client, "nested parent or client mismatch")
    require(abs(inner - outer) >= 32768, "overlapping nested stack")
    # The saved handoff (48), service frame (48) and PUSHAD/PUSHFD (36)
    # must fit below the lowest of the three still-live outer locals.
    require(low <= old == back <= high - (48 + 48 + 36) and not old % 4,
            "nested ESP outside outer stack or not restored")
    validate_slots(inner, depth, params, countptr, regs)
    # Below all three child locals are PUSHAD/PUSHFD (36) and sregs (48).
    # At sregs+4 the saved ESI is aligned, so its low byte differs from 0xA5.
    first_changed = inner + 32768 - 64 - depth
    require(first_changed <= min(params, countptr, regs) - (36 + 48 - 4),
            "nested depth too small for service frame")
    require(16 <= free <= phys <= 5120, "insufficient budget for two stacks")
    require(lines[1] == f"V14N calls=1 visits=2 error=0 count=6 phys={phys - 8} free={free - 8}",
            "nested result or frame budget")
    print(f"nested calls=1 visits=2 changed_depth={depth} bytes")
