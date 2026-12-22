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
 *    and then returns where the frame pointed (winx_int21_entry).
 *
 * Without the desktop (VM 1 with no protected-mode client: the DOS prompt
 * before the shell starts or after it ended, MS-DOS mode) there is no
 * window to ask. There the EXEC becomes one of W32RUN.COM (next to
 * W98RW.SYS), with the program and its arguments as W32RUN's command
 * tail; a 16-bit Windows program goes to W16RUN.EXE the same way. DOS
 * runs W32RUN as any child: the call returns when the program has ended,
 * and AH=4Dh gives its exit code (winx_vm1). */
#include "kernel.h"
#include "kfs.h"
#include "vmmint.h"

static u16 wx_seg, wx_off;          /* INT 21h, then winx_back */
static u16 w1_seg, w1_off;          /* INT 21h, then vm1_back */
static void vm1_back(struct regs *r);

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
    if (!v86_int_stub(0x21, vm1_back, &w1_seg, &w1_off))
        kprintf("winexec: no V86 stub left: Windows programs need W32RUN without the desktop\n");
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
static int is_windows_kind(const char *full);
static int is_windows(const char *full) { return is_windows_kind(full) != 0; }

/* 1 a PE image, 2 an NE image for Windows, 0 neither */
static int is_windows_kind(const char *full)
{
    u8 h[64], n[0x38];
    if (lfn_kread(full, 0, h, sizeof h) != (int)sizeof h || h[0] != 'M' || h[1] != 'Z')
        return 0;
    u32 o = h[0x3C] | (u32)h[0x3D] << 8 | (u32)h[0x3E] << 16 | (u32)h[0x3F] << 24;
    if (o < 0x40 || o > 0x01000000u || lfn_kread(full, o, n, sizeof n) != (int)sizeof n)
        return 0;
    if (n[0] == 'P' && n[1] == 'E' && !n[2] && !n[3])
        return 1;
    return n[0] == 'N' && n[1] == 'E' && (n[0x36] == 0 || n[0x36] == 2 || n[0x36] == 4) ? 2 : 0;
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

/* ------------------------------------------- VM 1 without the desktop */

/* The frame on the caller's V86 stack while DOS runs W32RUN for it (our
 * choice, as lfn.c's calls through DOS): the caller's registers, then
 * W32RUN's parameter block, command tail and path. */
#define W1_MAGIC 0x3157
#define W1_IP 2
#define W1_CS 4
#define W1_FL 6
#define W1_DS 8
#define W1_DX 10
#define W1_ES 12
#define W1_BX 14
#define W1_SP 16
#define W1_BLK 18                   /* 14 bytes: environment, tail, two FCBs */
#define W1_TAIL 32                  /* a length, up to 126 characters, CR */
#define W1_PATH 160
#define W1_ROOM 64                  /* our choice: stack the INT 21h still needs below it */

static int has_blank(const char *s)
{
    for (; *s; s++)
        if (*s == ' ' || *s == '\t')
            return 1;
    return 0;
}

static u32 cat(char *d, u32 n, u32 size, const char *s)
{
    while (*s && n < size)
        d[n++] = *s++;
    return *s ? size + 1 : n;
}

/* VM 1 has no client: the desktop is not running */
static int vm1_applies(const struct vm *v)
{
    return v && v->id == 1 && w1_seg && !dpmi_vm_client((struct vm *)v);
}

/* INT 21h AX=4B00h of a Windows program in VM 1 without the desktop:
 * the call becomes EXEC of W32RUN.COM (1), or DOS runs the file (0) */
static int winx_vm1(struct regs *r)
{
    struct vm *v = vm_cur;
    char p[128], full[264], run[160], w16[160], tail[130];
    if (!vm1_applies(v) || !get_str(((uptr)(u16)r->v86_ds << 4) + (u16)r->edx, p, sizeof p) ||
        lfn_full(p, full, sizeof full))
        return 0;
    int kind = is_windows_kind(full);
    if (!kind)
        return 0;
    const char *dir = vmm_windir();
    u32 rn = cat(run, 0, sizeof run - 1, dir);
    rn = cat(run, rn, sizeof run - 1, "W32RUN.COM");
    if (rn >= sizeof run)
        return 0;
    run[rn] = 0;
    if (has_blank(run))
        return 0;
    u8 probe[2];
    if (lfn_kread(run, 0, probe, 2) != 2) {
        kprintf("winexec: no %s: %s runs as DOS sees it\n", run, full);
        return 0;
    }
    const char *prog = !has_blank(full) ? full : !has_blank(p) ? p : NULL;
    if (!prog)
        return 0;
    /* W32RUN's tail: " program arguments", or for a 16-bit Windows
     * program " W16RUN.EXE "program" arguments" (as CreateProcess runs it) */
    u32 n = 0;
    tail[0] = 0;
    n = cat(tail, n, 126, " ");
    if (kind == 2) {
        u32 wn = cat(w16, 0, sizeof w16 - 1, dir);
        wn = cat(w16, wn, sizeof w16 - 1, "W16RUN.EXE");
        if (wn >= sizeof w16)
            return 0;
        w16[wn] = 0;
        if (has_blank(w16))
            return 0;
        if (lfn_kread(w16, 0, probe, 2) != 2) {
            kprintf("winexec: no %s: %s runs as DOS sees it\n", w16, full);
            return 0;
        }
        n = cat(tail, n, 126, w16);
        n = cat(tail, n, 126, " \"");
        n = cat(tail, n, 126, prog);
        n = cat(tail, n, 126, "\"");
    } else
        n = cat(tail, n, 126, prog);
    /* the caller's arguments, the leading blanks dropped */
    uptr blk = ((uptr)(u16)r->v86_es << 4) + (u16)r->ebx;
    LAUNDER(blk);
    uptr t = ((uptr)peek16(blk + 4) << 4) + peek16(blk + 2);
    LAUNDER(t);
    u32 tl = peek8(t), i = 1;
    if (tl > 126)
        tl = 126;
    while (i <= tl && (peek8(t + i) == ' ' || peek8(t + i) == '\t'))
        i++;
    if (i <= tl && peek8(t + i) != '\r' && peek8(t + i))
        n = cat(tail, n, 126, " ");
    for (; i <= tl && n <= 126; i++) {
        u8 c = peek8(t + i);
        if (c == '\r' || !c)
            break;
        if (n == 126) {
            n = 127;
            break;
        }
        tail[n++] = (char)c;
    }
    if (n > 126) {
        kprintf("winexec: %s: the command line is too long for W32RUN\n", full);
        return 0;
    }
    u32 size = (W1_PATH + rn + 2) & ~1u;
    u16 sp = (u16)r->esp;
    if (sp < size + W1_ROOM)
        return 0;
    u16 nsp = (u16)(sp - size);
    uptr b = ((uptr)(u16)r->ss << 4) + nsp;
    LAUNDER(b);
    poke16(b, W1_MAGIC);
    poke16(b + W1_IP, (u16)(r->eip + 2));
    poke16(b + W1_CS, (u16)r->cs);
    poke16(b + W1_FL, (u16)r->eflags);
    poke16(b + W1_DS, (u16)r->v86_ds);
    poke16(b + W1_DX, (u16)r->edx);
    poke16(b + W1_ES, (u16)r->v86_es);
    poke16(b + W1_BX, (u16)r->ebx);
    poke16(b + W1_SP, sp);
    poke16(b + W1_BLK, peek16(blk));                   /* the caller's environment */
    poke16(b + W1_BLK + 2, (u16)(nsp + W1_TAIL));
    poke16(b + W1_BLK + 4, (u16)r->ss);
    for (u32 k = 6; k < 14; k += 2)                     /* its FCBs */
        poke16(b + W1_BLK + k, peek16(blk + k));
    poke8(b + W1_TAIL, (u8)n);
    for (u32 k = 0; k < n; k++)
        poke8(b + W1_TAIL + 1 + k, (u8)tail[k]);
    poke8(b + W1_TAIL + 1 + n, '\r');
    for (u32 k = 0; k <= rn; k++)
        poke8(b + W1_PATH + k, (u8)run[k]);
    kprintf("winexec: VM 1 has no desktop: %s runs through W32RUN\n", full);
    r->esp = (r->esp & 0xFFFF0000u) | nsp;
    r->v86_ds = r->ss;
    SET16(r->edx, nsp + W1_PATH);
    r->v86_es = r->ss;
    SET16(r->ebx, nsp + W1_BLK);
    r->cs = w1_seg;
    r->eip = w1_off;
    return 1;
}

/* DOS's EXEC of W32RUN returned to the stub: the caller's registers back,
 * EXEC's CF and AX kept */
static void vm1_back(struct regs *r)
{
    u16 sp = (u16)r->esp;
    uptr b = ((uptr)(u16)r->ss << 4) + sp;
    LAUNDER(b);
    if (peek16(b) != W1_MAGIC)
        panic("winexec: the frame of W32RUN's EXEC is gone");
    u32 cf = r->eflags & EFL_CF;
    if (cf)
        kprintf("winexec: DOS did not run W32RUN, error %u\n", (u16)r->eax);
    r->eip = peek16(b + W1_IP);
    r->cs = peek16(b + W1_CS);
    u16 f = (u16)((peek16(b + W1_FL) & ~EFL_CF) | cf);
    r->eflags = (r->eflags & 0xFFFF0000u) | (f & 0x0FD5u) | EFL_IOPL3 | 2;
    r->v86_ds = peek16(b + W1_DS);
    SET16(r->edx, peek16(b + W1_DX));
    r->v86_es = peek16(b + W1_ES);
    SET16(r->ebx, peek16(b + W1_BX));
    r->esp = (r->esp & 0xFFFF0000u) | peek16(b + W1_SP);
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
    if (winx_vm1(r))
        return 1;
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
