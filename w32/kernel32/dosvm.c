/* KERNEL32.DLL for win98rw: DOS VMs for the GUI (the MS-DOS Prompt window)
 * and display ownership, as thin wrappers around the kernel's INT 2Fh
 * AH=D9h functions (kernel/vm.c). Our own exports, W98RW_*; programs find
 * them with GetProcAddress, so either side can come first.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

static u32 d9(u32 ax, u32 bx, u32 cx, u32 dx, u32 si, void *di, u32 *ax_out, u32 *bx_out, u32 *cx_out)
{
    u8 cf;
    __asm__ volatile("push %%es\n push %%ds\n pop %%es\n int $0x2f\n pop %%es"
                     : "=@ccc"(cf), "+a"(ax), "+b"(bx), "+c"(cx), "+d"(dx), "+S"(si), "+D"(di)
                     : : "memory");
    if (ax_out) *ax_out = ax;
    if (bx_out) *bx_out = bx;
    if (cx_out) *cx_out = cx;
    return cf;
}

/* The GUI takes the display (on) or gives it up. fb/size: its frame
 * buffer, mapped to a scratch page while a DOS VM has the screen. */
EXPORT BOOL WINAPI W98RW_DisplayOwner(BOOL on, void *fb, DWORD size)
{
    return !d9(0xD909, 0, on ? 1 : 0, (u32)fb, fb ? size : 0, NULL, NULL, NULL, NULL);
}

/* Events for the display owner (poll them when idle): 1 the screen is yours
 * again (set your mode, repaint), 2 VM *vm wants full screen (set text mode
 * 3, then W98RW_DosVmFullScreen), 4 a DOS window's VM ended, 8 a VM went
 * full screen. *focus: the VM on the screen. */
EXPORT DWORD WINAPI W98RW_DisplayEvents(LPDWORD vm, LPDWORD focus)
{
    u32 ax, bx, cx;
    if (d9(0xD90A, 0, 0, 0, 0, NULL, &ax, &bx, &cx))
        return 0;
    if (vm) *vm = bx & 0xFFFF;
    if (focus) *focus = cx & 0xFFFF;
    return ax & 0xFFFF;
}

/* A DOS VM's text screen: a 16-byte header (mode, columns, rows, flags 1
 * text 2 full screen 4 changed 8 in a window 10h waits for full screen,
 * cursor column/row, cursor start/end line, start offset, VM id, mouse
 * flags: 1 a program uses INT 33h, 2 its cursor is shown; flag 20h: a
 * graphics mode shown in the window, W98RW_DosVmGraphics) and the
 * character/attribute pairs. Bytes stored, 0 if there is no such VM. */
EXPORT DWORD WINAPI W98RW_DosVmScreen(DWORD vm, LPVOID buf, DWORD size)
{
    u32 ax;
    if (d9(0xD906, vm, size, 0, 0, buf, &ax, NULL, NULL))
        return 0;
    return ax;
}

/* Keys (set 1 scan codes, make and break) for a DOS VM; how many it took. */
EXPORT DWORD WINAPI W98RW_DosVmKeys(DWORD vm, const BYTE *codes, DWORD n)
{
    u32 cx;
    if (d9(0xD907, vm, n, 0, (u32)codes, NULL, NULL, NULL, &cx))
        return 0;
    return cx;
}

/* The mouse over a DOS window: the pointer at x, y in the window's client
 * area (pixels), cell = the character cell's width | height << 8, buttons
 * (bit 0 left, 1 right, 2 middle) | wheel notches << 8 (signed, toward the
 * user positive). The VM's INT 33h (kernel/vmouse.c) sees it. */
EXPORT BOOL WINAPI W98RW_DosVmMouse(DWORD vm, int x, int y, DWORD buttons, DWORD cell)
{
    return !d9(0xD90B, vm, (u32)x, (u32)y, buttons, (void *)cell, NULL, NULL, NULL);
}

/* The picture of a DOS window's VM in a graphics mode (screen header flag
 * 20h): a 16-byte header (mode, memory layout, width and height as words,
 * changed, character height), the DAC (256 x R, G, B, 6 bits each) and a
 * byte per pixel, a DAC index, top line first. only_changed: just the
 * header when nothing changed. Bytes stored, 0 if not in such a mode. */
EXPORT DWORD WINAPI W98RW_DosVmGraphics(DWORD vm, LPVOID buf, DWORD size, BOOL only_changed)
{
    u32 ax;
    if (d9(0xD90E, vm, size, only_changed ? 1 : 0, 0, buf, &ax, NULL, NULL))
        return 0;
    return ax;
}

/* Characters (OEM code page) into a DOS VM's keyboard buffer, as typed;
 * how many it took (the BIOS buffer holds 15). */
EXPORT DWORD WINAPI W98RW_DosVmPaste(DWORD vm, const BYTE *text, DWORD n)
{
    u32 cx;
    if (d9(0xD90C, vm, n, 0, (u32)text, NULL, NULL, NULL, &cx))
        return 0;
    return cx;
}

/* Full screen or back into the window. The screen must be in text mode 3,
 * or, for a VM in a graphics mode in its window, in that mode (the BIOS's
 * mode set without clearing, AL bit 7). */
EXPORT BOOL WINAPI W98RW_DosVmFullScreen(DWORD vm, BOOL full)
{
    return !d9(0xD908, vm, full ? 1 : 0, 0, 0, NULL, NULL, NULL, NULL);
}

/* Ask the display owner (USER32) to put a DOS window's VM full screen,
 * as Alt+Enter does: it sees event 2, sets text mode 3 (or the VM's
 * graphics mode) and calls
 * W98RW_DosVmFullScreen. The VM waits until then. */
EXPORT BOOL WINAPI W98RW_DosVmRequestFullScreen(DWORD vm)
{
    return !d9(0xD908, vm, 2, 0, 0, NULL, NULL, NULL, NULL);
}

/* A new DOS VM running a program (NULL: COMSPEC, the command shell) with
 * an argument line. It starts in the background; for the display owner it
 * is a DOS window. Returns its VM id, 0 on failure. The VM is a copy of
 * this program's real-mode side (W32RUN); a real-mode stub in the DOS
 * transfer buffer creates it and, in the new VM, runs the program and
 * ends the VM when the program ends. */
EXPORT DWORD WINAPI W98RW_DosVmCreate(LPCSTR program, LPCSTR args)
{
    static const u8 stub[] = {
        0xB8, 0x01, 0xD9,           /* mov ax, 0D901h */
        0xCD, 0x2F,                 /* int 2Fh */
        0x72, 0x27,                 /* jc .ret */
        0x85, 0xC0,                 /* test ax, ax */
        0x75, 0x23,                 /* jnz .ret (the parent) */
        0x0E, 0x1F,                 /* push cs / pop ds */
        0xB8, 0, 0,                 /* mov ax, psp         (+14) */
        0x8E, 0xC0,                 /* mov es, ax */
        0x26, 0xC7, 0x06, 0x2C, 0x00, 0, 0,  /* mov word [es:2Ch], env (+23) */
        0x0E, 0x07,                 /* push cs / pop es */
        0xB8, 0x00, 0x4B,           /* mov ax, 4B00h */
        0xBA, 0, 0,                 /* mov dx, path        (+31) */
        0xBB, 0, 0,                 /* mov bx, pblock      (+34) */
        0xCD, 0x21,                 /* int 21h */
        0xB8, 0x02, 0xD9,           /* mov ax, 0D902h */
        0xCD, 0x2F,                 /* int 2Fh */
        0xF4, 0xEB, 0xFD,           /* .hang: hlt / jmp .hang */
        0xCB,                       /* .ret: retf */
    };
    char path[128];
    cwd_sync();                     /* the new machine starts in the caller's directory */
    if (!program || !*program) {
        if (!GetEnvironmentVariableA("COMSPEC", path, sizeof path))
            strcpy_(path, "C:\\COMMAND.COM");
    } else {
        u32 n = strlen(program);
        if (n >= sizeof path)
            return 0;
        memcpy(path, program, n + 1);
    }
    u32 alen = args ? strlen(args) : 0;
    if (alen > 125)
        return 0;

    /* at the end of the transfer buffer: stub, path, tail, FCB, block */
    u8 *b = xb + XB_DATA - 0x200;
    u16 base = xb_off(b);
    memcpy(b, stub, sizeof stub);
    enum { PATH = 0x30, TAIL = 0xB0, FCB = 0x130, PB = 0x140 };
    u16 o_path = (u16)(base + PATH), o_tail = (u16)(base + TAIL), o_fcb = (u16)(base + FCB);
    u16 o_pb = (u16)(base + PB);
    /* In the new VM W32RUN's PSP gets its environment segment back (the
     * DPMI host put a selector there): COMMAND.COM reads its parent's. */
    b[14] = (u8)boot.psp; b[15] = (u8)(boot.psp >> 8);
    b[23] = (u8)boot.envseg; b[24] = (u8)(boot.envseg >> 8);
    b[31] = (u8)o_path; b[32] = (u8)(o_path >> 8);
    b[34] = (u8)o_pb; b[35] = (u8)(o_pb >> 8);
    memcpy(b + PATH, path, strlen(path) + 1);
    u8 *t = b + TAIL;
    t[0] = (u8)(alen ? alen + 1 : 0);
    if (alen) {
        t[1] = ' ';
        memcpy(t + 2, args, alen);
    }
    t[1 + (alen ? alen + 1 : 0)] = '\r';
    memset(b + FCB, 0, 16);
    u16 *pb = (u16 *)(b + PB);
    pb[0] = 0;                      /* inherit: the stub put the segment back in PSP:2Ch */
    pb[1] = o_tail; pb[2] = boot.rmseg;
    pb[3] = o_fcb; pb[4] = boot.rmseg;
    pb[5] = o_fcb; pb[6] = boot.rmseg;

    struct rm *r = (struct rm *)(xb + XB_DATA);
    memset(r, 0, sizeof *r);
    r->cs = boot.rmseg;
    r->ip = base;
    r->ds = r->es = boot.rmseg;
    u32 cf;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf) : "a"(0x0301), "b"(0), "c"(0), "D"(r)
                     : "memory", "cc", "edx", "esi");
    if (cf || (r->flags & 1) || !(r->eax & 0xFFFF)) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    return r->eax & 0xFFFF;
}
