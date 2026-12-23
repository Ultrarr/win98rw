/* Transitions between our flat 32-bit code and 16-bit Windows code, all
 * at ring 3 in the one DPMI client (see docs/cleanroom/win16-display.md,
 * section 3).
 *
 * 32 -> 16: w16_call16_asm switches to the 16-bit stack the caller has
 * prepared (return address = the return stub in the thunk segment, then
 * the Pascal arguments), loads the registers and jumps to the target. The
 * callee's RETF lands on the return stub, which jumps far to w16_ret32.
 *
 * 16 -> 32: an imported entry point of a built-in module is a stub in the
 * thunk segment: PUSH DWORD id ; JMP FAR w16_entry32. w16_entry32 saves
 * the 16-bit registers on the 16-bit stack (struct w16frame), switches to
 * the flat stack and calls w16_dispatch(sp16, ss16), which sets the
 * results in the frame and w16_jret to the stub's RETF n.
 *
 * w16_quick_asm is the short way for a call that takes no registers and
 * returns only DX:AX, for GDI32's thousands of calls into the display
 * driver; its callee returns through a stub of its own to w16_quick_ret.
 *
 * Calls nest: the flat stack pointer of the innermost 32 -> 16 call is
 * kept in w16_saved_esp, the previous value is saved on the flat stack.
 * 16-bit code on a stack not ours (a VxD calling a driver back nested,
 * at interrupt time, whatever flat code then runs) enters on a spare
 * flat stack instead, and what it calls back in turn stays on both.
 * SPDX-License-Identifier: GPL-2.0-or-later */

        .data
        .globl  _w16_flat_cs, _w16_flat_ds, _w16_flat_ss, _w16_flat_fs, _w16_flat_gs
        .globl  _w16_saved_esp, _w16_jret, _w16_ret_flags
_w16_flat_cs:   .word 0
_w16_flat_ds:   .word 0
_w16_flat_ss:   .word 0
_w16_flat_fs:   .word 0
_w16_flat_gs:   .word 0
        .p2align 2
_w16_saved_esp: .long 0
_w16_target:    .long 0
                .word 0
        .p2align 2
_w16_jret:      .long 0
                .word 0
        .p2align 2
_w16_ret_eax:   .long 0
_w16_ret_edx:   .long 0
_w16_ret_ecx:   .long 0
_w16_ret_ebx:   .long 0
_w16_ret_esi:   .long 0
_w16_ret_edi:   .long 0
_w16_ret_flags: .long 0
_w16_ret_es:    .long 0

        .bss
        .p2align 4
_w16_spare:
        .space  16384
_w16_spare_top:

        .text
/* u32 w16_call16_asm(u32 off, u16 sel, u16 ss, u16 sp, struct w16regs *r)
 * Returns the 16-bit SP just after RETF.
 * r: eax 0, ebx 4, ecx 8, edx 12, esi 16, edi 20, ds 24, es 26 */
        .globl  _w16_call16_asm
_w16_call16_asm:
        pushl   %ebp
        pushl   %ebx
        pushl   %esi
        pushl   %edi
        pushl   %fs
        pushl   %gs
        movl    28(%esp), %eax
        movl    %eax, _w16_target
        movl    32(%esp), %eax
        movw    %ax, _w16_target+4
        movl    36(%esp), %ecx          /* 16-bit SS */
        movl    40(%esp), %edx          /* 16-bit SP */
        movl    44(%esp), %ebx          /* registers */
        pushl   %fs:0x108               /* W98RW_TEB_FLAT_ESP */
        pushl   _w16_flat_fs            /* and _w16_flat_gs: this thread's TEB comes back */
        movw    %fs, _w16_flat_fs       /* to the calls the 16-bit code makes into us */
        movw    %gs, _w16_flat_gs
        pushl   _w16_saved_esp
        pushl   %ebx
        movl    %esp, _w16_saved_esp
        movl    %esp, %fs:0x108
        movw    %ss, _w16_flat_ss
        movw    %cx, %ss
        movzwl  %dx, %esp
        movl    0(%ebx), %eax
        movl    8(%ebx), %ecx
        movl    12(%ebx), %edx
        movl    16(%ebx), %esi
        movl    20(%ebx), %edi
        movw    26(%ebx), %es
        movl    4(%ebx), %ebp
        movw    24(%ebx), %ds
        movl    %ebp, %ebx
        xorl    %ebp, %ebp
        ljmp    *%cs:_w16_target

/* reached from the return stub with the 16-bit stack still loaded */
        .globl  _w16_ret32
_w16_ret32:
        movw    %cs:_w16_flat_ds, %ds
        pushfl
        popl    _w16_ret_flags
        movl    %eax, _w16_ret_eax
        movl    %edx, _w16_ret_edx
        movl    %ecx, _w16_ret_ecx
        movl    %ebx, _w16_ret_ebx
        movl    %esi, _w16_ret_esi
        movl    %edi, _w16_ret_edi
        movw    %es, %ax
        movw    %ax, _w16_ret_es
        movw    %ds, %ax
        movw    %ax, %es
        movzwl  %sp, %edx
        movw    _w16_flat_ss, %ss
        movl    _w16_saved_esp, %esp
        cld
        popl    %ebx                    /* registers */
        movl    _w16_ret_eax, %eax
        movl    %eax, 0(%ebx)
        movl    _w16_ret_ebx, %ecx
        movl    %ecx, 4(%ebx)
        movl    _w16_ret_ecx, %ecx
        movl    %ecx, 8(%ebx)
        movl    _w16_ret_edx, %ecx
        movl    %ecx, 12(%ebx)
        movl    _w16_ret_esi, %ecx
        movl    %ecx, 16(%ebx)
        movl    _w16_ret_edi, %ecx
        movl    %ecx, 20(%ebx)
        movl    _w16_ret_es, %ecx
        movw    %cx, 26(%ebx)
        movl    %edx, %eax
        popl    _w16_saved_esp
        popl    _w16_flat_fs            /* and _w16_flat_gs */
        popl    %ecx
        popl    %gs
        popl    %fs
        movl    %ecx, %fs:0x108
        popl    %edi
        popl    %esi
        popl    %ebx
        popl    %ebp
        ret

/* u32 w16_quick_asm(u32 off, u32 sel, u32 ss, u32 sp): the registers are 0
 * and DS = SS for the callee. Returns DX:AX. */
        .globl  _w16_quick_asm
_w16_quick_asm:
        pushl   %ebp
        pushl   %ebx
        pushl   %esi
        pushl   %edi
        pushl   %fs
        pushl   %gs
        movl    28(%esp), %eax
        movl    32(%esp), %ebx
        movl    36(%esp), %ecx
        movl    40(%esp), %edx
        movl    %eax, _w16_target
        movw    %bx, _w16_target+4
        pushl   %fs:0x108
        pushl   _w16_flat_fs            /* and _w16_flat_gs */
        pushl   _w16_saved_esp
        movw    %fs, _w16_flat_fs
        movw    %gs, _w16_flat_gs
        movw    %ss, _w16_flat_ss
        movl    %esp, _w16_saved_esp
        movl    %esp, %fs:0x108
        xorl    %eax, %eax
        xorl    %ebx, %ebx
        xorl    %esi, %esi
        xorl    %edi, %edi
        xorl    %ebp, %ebp
        movw    %ax, %es
        movw    %cx, %ds
        movw    %cx, %ss
        movl    %edx, %esp
        xorl    %ecx, %ecx
        xorl    %edx, %edx
        ljmp    *%cs:_w16_target

/* reached from its return stub, still on the 16-bit stack */
        .globl  _w16_quick_ret
_w16_quick_ret:
        movw    %cs:_w16_flat_ds, %cx
        movw    %cx, %ds
        movw    %cx, %es
        movw    _w16_flat_ss, %ss
        movl    _w16_saved_esp, %esp
        cld
        shll    $16, %edx
        movw    %ax, %dx
        movl    %edx, %eax
        popl    _w16_saved_esp
        popl    _w16_flat_fs            /* and _w16_flat_gs */
        popl    %ecx
        popl    %gs
        popl    %fs
        movl    %ecx, %fs:0x108
        popl    %edi
        popl    %esi
        popl    %ebx
        popl    %ebp
        ret

/* entry from a 16-bit import stub: [SP] = id, then the far return address */
        .globl  _w16_entry32
_w16_entry32:
        pushl   %ds
        pushl   %es
        pushl   %fs
        pushl   %gs
        pushal
        cld
        movw    %cs:_w16_flat_ds, %ds
        movw    %cs:_w16_flat_ds, %es
        movw    _w16_flat_fs, %fs
        movw    _w16_flat_gs, %gs
        movw    %ss, %cx
        movzwl  %sp, %edx
        movl    _w16_saved_esp, %eax
        cmpw    _w16_stack_sel, %cx
        je      1f
        cmpw    _w16_task_ss, %cx       /* a Win16 task's own stack (task16.c) */
        je      1f
        cmpl    $_w16_spare, %eax       /* a foreign stack: the spare one, below what */
        jb      2f                      /* an outer call from there has on it */
        cmpl    $_w16_spare_top, %eax
        jbe     1f
2:      movl    $_w16_spare_top, %eax
1:      movw    _w16_flat_ss, %ss
        movl    %eax, %esp
        pushl   %ecx
        pushl   %edx
        call    _w16_dispatch
        popl    %edx
        popl    %ecx
        movw    %cx, %ss
        movl    %edx, %esp
        popal
        popl    %gs
        popl    %fs
        popl    %es
        popl    %ds
        addl    $4, %esp
        ljmp    *%cs:_w16_jret

/* u32 w16_call_sl(u32 target, u32 ebx, u32 *out): a 32-bit target of a
 * 16 -> 32 flat thunk (docs/cleanroom/win16-thunks.md, 6.5). It finds the
 * 16-bit arguments at EBX + 16h, returns with MOV ESP, EBP / RET, so EBP
 * points at the return address, and leaves the result in EAX and EDX and
 * the bytes to pop in CL. out[0] = EDX, out[1] = ECX; returns EAX. */
        .globl  _w16_call_sl
_w16_call_sl:
        pushl   %ebp
        pushl   %ebx
        pushl   %esi
        pushl   %edi
        movl    20(%esp), %eax          /* target */
        movl    24(%esp), %ebx          /* the 16-bit arguments - 16h */
        leal    -4(%esp), %ebp
        call    *%eax
        movl    28(%esp), %esi          /* out */
        movl    %edx, 0(%esi)
        movl    %ecx, 4(%esi)
        popl    %edi
        popl    %esi
        popl    %ebx
        popl    %ebp
        ret
