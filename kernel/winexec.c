/* SPDX-License-Identifier: GPL-2.0-or-later
 * Windows programs started from DOS VMs, as in a Windows 98 DOS box
 * (docs/cleanroom/winexec.md).
 *
 * A program in a DOS window that runs a Windows program (a PE file, or an
 * NE file for Windows) with INT 21h AX=4B00h does not get the program's
 * DOS stub ("This program requires Microsoft Windows"): the program
 * starts on the desktop, and the call returns once it has started (or
 * with the error that kept it from starting). COMMAND.COM's own EXEC is
 * such a call, so typing a Windows program's name at the prompt starts
 * it. START.COM (INT 2Fh AX=D912h) starts a program or opens a document
 * as the shell does, and with /W waits until the program ends.
 *
 * The kernel cannot start a Win32 process itself; the DOS window that
 * shows the VM does (DOSPRMPT, the VM's display owner's side). The VM
 * asks and waits, out of the scheduler, the way a VM waiting for VCPI's
 * answer does: its screen header gets flag 80h, the window takes the
 * request (AL=10h), starts the program and answers (AL=11h). The VM's
 * INT 21h is then retried and returns the answer.
 *
 * Where the call is made:
 *  - an INT 21h instruction of V86 code: it waits at the instruction,
 *    which is retried until the answer has come (winx_int21);
 *  - a call that reaches DOS's handler with an IRET frame (a DPMI
 *    client's INT 21h, translated or not, INT 31h AX=0300h): the frame is
 *    taken off and the VM goes on at a stub that makes the INT 21h again
 *    and then returns where the frame pointed (winx_int21_entry). */
#include "kernel.h"
#include "kfs.h"

static u16 wx_seg, wx_off;          /* INT 21h, then winx_back */

static void winx_back(struct regs *r)
{
    struct vm *v = vm_cur;
    r->cs = v->wx_ret_cs;
    r->eip = v->wx_ret_ip;
}

void winx_init(void)
{
    if (!v86_int_stub(0x21, winx_back, &wx_seg, &wx_off))
        kprintf("winexec: no V86 stub left: DOS programs of DPMI clients run Windows programs' DOS stubs\n");
}

void winx_reset(struct vm *v)
{
    v->wx_state = 0;
    v->wx_flags = 0;
    v->wx_len = 0;
}

/* a VM that has a window to start programs for it */
static int applies(const struct vm *v)
{
    return v && v->id != 1 && v->dosbox && vm_display_owner();
}

static int get_str(uptr a, char *buf, u32 size)
{
    for (u32 i = 0; i < size; i++) {
        uptr p = a + i;
        LAUNDER(p);
        if (!(buf[i] = (char)peek8(p)))
            return 1;
    }
    return 0;
}

/* A Windows program: a PE image, or an NE image whose target system
 * (byte 36h of the NE header) is Windows (2), Windows/386 (4) or not
 * given (0, the first Windows programs). An NE file for OS/2 (1) runs
 * its DOS part, as on Windows 98: Borland's 16-bit DPMI programs are such
 * files, with a stub that loads RTM.EXE. */
static int is_windows(const char *full)
{
    u8 h[64], n[0x38];
    if (lfn_kread(full, 0, h, sizeof h) != (int)sizeof h || h[0] != 'M' || h[1] != 'Z')
        return 0;
    u32 o = h[0x3C] | (u32)h[0x3D] << 8 | (u32)h[0x3E] << 16 | (u32)h[0x3F] << 24;
    if (o < 0x40 || o > 0x01000000u || lfn_kread(full, o, n, sizeof n) != (int)sizeof n)
        return 0;
    if (n[0] == 'P' && n[1] == 'E' && !n[2] && !n[3])
        return 1;
    return n[0] == 'N' && n[1] == 'E' && (n[0x36] == 0 || n[0x36] == 2 || n[0x36] == 4);
}

/* text: program, arguments, folder (the VM's current one) */
static int put_text(struct vm *v, const char *prog, const char *args, u32 alen)
{
    char dir[264];
    if (lfn_full(".", dir, sizeof dir))
        dir[0] = 0;
    u32 pl = strlen(prog) + 1, dl = strlen(dir) + 1;
    if (pl + alen + 1 + dl > sizeof v->wx_text)
        return 0;
    char *t = v->wx_text;
    memcpy(t, prog, pl);
    memcpy(t + pl, args, alen);
    t[pl + alen] = 0;
    memcpy(t + pl + alen + 1, dir, dl);
    v->wx_len = (u16)(pl + alen + 1 + dl);
    return 1;
}

static void ask(struct vm *v, u16 flags)
{
    v->wx_flags = flags;
    v->wx_state = 1;
    kprintf("winexec: VM %u starts %s%s\n", v->id, v->wx_text, flags & WX_WAIT ? " and waits" : "");
    wake_input_waiters();
}

/* INT 21h AX=4B00h with DS:DX and ES:BX as real-mode pointers: a request
 * if it names a Windows program (1), else 0 (DOS runs it) */
static int exec_request(struct regs *r)
{
    struct vm *v = vm_cur;
    char p[128], full[264], args[128];
    if (!applies(v) || !get_str(((uptr)(u16)r->v86_ds << 4) + (u16)r->edx, p, sizeof p) ||
        lfn_full(p, full, sizeof full) || !is_windows(full))
        return 0;
    /* the command tail: a length, the characters, CR */
    uptr blk = ((uptr)(u16)r->v86_es << 4) + (u16)r->ebx;
    LAUNDER(blk);
    uptr tail = ((uptr)peek16(blk + 4) << 4) + peek16(blk + 2);
    LAUNDER(tail);
    u32 n = peek8(tail), k = 0, i = 1;
    if (n > 126)
        n = 126;
    while (i <= n && (peek8(tail + i) == ' ' || peek8(tail + i) == '\t'))
        i++;
    for (; i <= n; i++) {
        u8 c = peek8(tail + i);
        if (c == '\r' || !c)
            break;
        args[k++] = (char)c;
    }
    if (!put_text(v, full, args, k))
        return 0;
    ask(v, WX_INT21);
    return 1;
}

/* the answer to the call at r: CF and AX (a DOS error), as EXEC's */
static void answer(struct vm *v, struct regs *r)
{
    if (v->wx_err) {
        SET16(r->eax, v->wx_err);
        r->eflags |= EFL_CF;
    } else
        r->eflags &= ~EFL_CF;
    winx_reset(v);
}

/* V86 INT 21h instruction (r at it): 1 if taken */
int winx_int21(struct regs *r)
{
    if ((u16)r->eax != 0x4B00)
        return 0;
    struct vm *v = vm_cur;
    if (v->wx_state && (v->wx_flags & WX_INT21)) {
        if (v->wx_state == 3) {
            answer(v, r);
            r->eip = (u16)(r->eip + 2);
        } else
            vm_yield(r);            /* not picked again until the answer */
        return 1;
    }
    if (!exec_request(r))
        return 0;
    vm_yield(r);
    return 1;
}

/* At DOS's INT 21h handler, the IRET frame on the V86 stack (r as dpmi.c
 * reflects a call): a Windows program's request goes on at the stub */
int winx_int21_entry(struct regs *r)
{
    if ((u16)r->eax != 0x4B00 || !wx_seg || !applies(vm_cur) || vm_cur->wx_state)
        return 0;
    if (!exec_request(r))
        return 0;
    struct vm *v = vm_cur;
    v86_iret(r);
    v->wx_ret_cs = (u16)r->cs;
    v->wx_ret_ip = (u16)r->eip;
    r->cs = wx_seg;
    r->eip = wx_off;
    return 1;
}

/* INT 2Fh AX=D910h-D913h (vm.c's api): 0 or an error for AX
 *   10h BX=VM, ES:DI=buffer, CX=size (the VM's window): the VM's request
 *       (screen header flag 80h): a word of flags (WX_*), then the
 *       program, its arguments and the folder, each ended by a zero.
 *       AX=bytes stored; 8 if there is none
 *   11h BX=VM, CX=0 started (or, waited for, ended) or a DOS error, EDX
 *       (DX from V86) = the exit code: the answer
 *   12h DS:SI=command line (a program or document, arguments), CX=flags
 *       (WX_WAIT, WX_SHOW), from a DOS window's VM (START.COM): asks its
 *       window to start it; 8 if a request is open, 6 no window
 *   13h the answer to 12h: AX=0 or a DOS error, DX:CX=exit code; AX=8
 *       while there is none yet (INT 2Fh AX=1680h waits for it) */
u32 winx_api(struct vm *t, u32 fn, struct regs *r, uptr es_base, uptr ds_base, int pm)
{
    u32 di = pm ? r->edi : (r->edi & 0xFFFF), si = pm ? r->esi : (r->esi & 0xFFFF);
    u32 cx = r->ecx & 0xFFFF;
    struct vm *v = vm_cur;
    switch (fn) {
    case 0x10: {
        if (!t)
            return 6;
        if (t->wx_state != 1)
            return 8;
        uptr d = es_base + di;
        if (d >= 0xC0000000u || cx > 0xC0000000u - d || cx < 2u + t->wx_len)
            return 7;
        LAUNDER(d);
        u8 *o = (u8 *)d;
        o[0] = (u8)t->wx_flags;
        o[1] = (u8)(t->wx_flags >> 8);
        memcpy(o + 2, t->wx_text, t->wx_len);
        t->wx_state = 2;
        if (pm) r->eax = 2u + t->wx_len; else SET16(r->eax, 2u + t->wx_len);
        return 0;
    }
    case 0x11:
        if (!t)
            return 6;
        if (t->wx_state != 2)
            return 8;
        t->wx_err = (u16)cx;
        t->wx_code = pm ? r->edx : (r->edx & 0xFFFF);
        t->wx_state = 3;
        if (cx)
            kprintf("winexec: VM %u: %s did not start, error %u\n", t->id, t->wx_text, cx);
        return 0;
    case 0x12: {
        char line[256];
        uptr a = ds_base + si;
        if (!applies(v))
            return 6;
        if (v->wx_state == 1 || v->wx_state == 2)
            return 8;
        if (a >= 0xC0000000u || !get_str(a, line, sizeof line) || !line[0])
            return 7;
        if (!put_text(v, line, "", 0))
            return 7;
        ask(v, (u16)(WX_SHELL | (cx & (WX_WAIT | WX_SHOW))));
        return 0;
    }
    case 0x13:
        if (!v->wx_state || (v->wx_flags & WX_INT21))
            return 6;
        if (v->wx_state != 3)
            return 8;
        SET16(r->eax, v->wx_err);
        SET16(r->ecx, v->wx_code);
        SET16(r->edx, v->wx_code >> 16);
        winx_reset(v);
        return 0;
    }
    return 1;
}
