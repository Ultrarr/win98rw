/* VDDPROBE.EXE - a Windows 3.1/9x program (Win16) that calls the VDD's
 * protected-mode API (INT 2Fh AX=1684h BX=000Ah) the way ATI's BASE
 * display driver does on a Rage Pro, and logs the registers it gets back
 * to C:\VDDPROBE.LOG: function 85h (VDD_GET_DISPLAY_CONFIG, ECX = 4Ah),
 * 8085h (the same with the monitor's data in any case) and function BFh
 * with the register values the driver leaves (EBX = 1, ECX = 4Ah, EDX = 0
 * or 25Fh). ES:DI points at a buffer filled with A5h; the log lists the bytes that changed. For comparing Windows 98 SE
 * with win98rw (docs/plan/display.md, C06d).
 * VDDPROBE /A also replays the mini-VDD queries (API 83h) that BASE makes
 * on AGP before DDHAL_SetInfo, with the display devnode from the 85h
 * reply, and logs each reply (C06d: what the mini-VDD tells the driver).
 * Some of them change the mini-VDD's state: on a Rage Pro the replay can
 * stop the machine, Windows 98 SE too. Use it on a throwaway disk.
 * VDDPROBE /M TEXT only logs TEXT and the monitor's fields of 85h and 8085h,
 * one line each, for series over registry values and modes.
 * Built with Open Watcom (mk/win16.mk).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <i86.h>

static unsigned long ra, rb, rc, rd, rs, rdi_, rfl;
static unsigned short res;
static unsigned long entry;                 /* the VDD's entry, seg:off */
static unsigned long in_esi = 0x12345678UL; /* ESI for the next call */
static unsigned char buf[256];
static HFILE log_file = HFILE_ERROR;
static char line[200];
#include "../../tests/lib/note16.h"

/* the entry point of the VDD (device 000Ah); 0 if none */
static unsigned long vdd_entry(void)
{
    unsigned short s = 0, o = 0;
    _asm {
        push es
        push di
        xor di, di
        mov es, di
        mov ax, 1684h
        mov bx, 000Ah
        int 2Fh
        mov s, es
        mov o, di
        pop di
        pop es
    }
    return (unsigned long)s << 16 | o;
}

/* one call: EAX, EBX, ECX, EDX in; ES:DI = buf; everything back */
static void vdd_call(unsigned long a, unsigned long b, unsigned long c, unsigned long d)
{
    unsigned short bseg = FP_SEG((void far *)buf), boff = FP_OFF((void far *)buf);
    ra = a; rb = b; rc = c; rd = d;
    _asm {
        .386
        push es
        push si
        push di
        push bp
        mov es, bseg
        movzx edi, boff
        mov esi, in_esi
        mov eax, ra
        mov ebx, rb
        mov ecx, rc
        mov edx, rd
        clc
        call dword ptr entry
        pushfd
        pop dword ptr rfl
        mov ra, eax
        mov rb, ebx
        mov rc, ecx
        mov rd, edx
        mov rs, esi
        mov rdi_, edi
        mov res, es
        pop bp
        pop di
        pop si
        pop es
    }
}

static void one(const char *what, unsigned long a, unsigned long b, unsigned long c, unsigned long d)
{
    int i, n = 0;
    for (i = 0; i < sizeof buf; i++)
        buf[i] = 0xA5;
    vdd_call(a, b, c, d);
    wsprintf(line, "VDDPROBE: %s in eax=%lx ebx=%lx ecx=%lx edx=%lx: eax=%lx ebx=%lx ecx=%lx edx=%lx "
             "esi=%lx edi=%lx es=%x cf=%d", (LPSTR)what, a, b, c, d, ra, rb, rc, rd, rs, rdi_, res,
             (int)(rfl & 1));
    note();
    for (i = 0; i < sizeof buf; i += 16) {
        int j, changed = 0;
        char *p = line;
        for (j = 0; j < 16; j++)
            if (buf[i + j] != 0xA5)
                changed = 1;
        if (!changed)
            continue;
        p += wsprintf(p, "VDDPROBE:   +%02x:", i);
        for (j = 0; j < 16; j++)
            p += wsprintf(p, " %02x", buf[i + j]);
        note();
        n++;
    }
    if (!n) {
        lstrcpy(line, "VDDPROBE:   buffer unchanged");
        note();
    }
}

/* The queries BASE's display driver sends through API 83h on AGP, in its
 * order on win98rw (W98RW.LOG, build 35b2406e5c), EBX = 1. EDX is the
 * display devnode where the driver passes it. SE's extra queries (9, 21h,
 * 3, 29h, 1Ch, 20h, 0Ch) follow with EDX = 0. */
static void replay(void)
{
    static const unsigned long q[][2] = {
        { 0x475C0000UL, 1 }, { 0x475C0001UL, 1 }, { 0x475C0002UL, 1 }, { 0x475C0003UL, 1 },
        { 0x15, 0x247 }, { 0x5, 0xC7 }, { 0x18, 1 }, { 0x11, 0xFFFF }, { 0x4, 0 },
        { 0x13, 1 }, { 0x16, 1 }, { 0x1E, 0xC }, { 0x1F, 0xC }, { 0xF, 0 },
        { 0x9, 0 }, { 0x21, 0 }, { 0x3, 0 }, { 0x29, 0 }, { 0x1C, 0 }, { 0x20, 0 }, { 0xC, 0 },
    };
    unsigned long dn;
    char what[24];
    int i, k;
    for (i = 0; i < sizeof buf; i++)
        buf[i] = 0xA5;
    vdd_call(0x85, 1, 0x4A, 0);
    dn = *(unsigned long *)(buf + 4);
    wsprintf(line, "VDDPROBE: display devnode %lx", dn);
    note();
    for (k = 0; k < sizeof q / sizeof q[0]; k++) {
        unsigned long d = q[k][1];
        if ((q[k][0] >> 16) == 0x475C || q[k][0] == 0x16)
            d = dn;
        wsprintf(what, "83h/%lx", q[k][0]);
        in_esi = 0;
        one(what, 0x83, 1, q[k][0], d);
    }
}

/* mode and monitor fields of 85h (or 8085h), after what */
static void monitor(unsigned long fn, const char *what)
{
    unsigned short far *w = (unsigned short far *)buf;
    int i;
    for (i = 0; i < sizeof buf; i++)
        buf[i] = 0;
    vdd_call(fn, 1, 0x4A, 0);
    wsprintf(line, "VDDPROBE: %s: %lxh eax=%lx flags %x %ux%ux%u refresh %u-%u h %u-%u v %u-%u pol %02x %02x node %d",
             (LPSTR)what, fn, ra, w[1], w[12], w[13], buf[30] * buf[31], w[17], w[16], w[18], w[19], w[20], w[21],
             buf[48], buf[49], (int)(*(unsigned long far *)(buf + 44) != 0));
    note();
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    OFSTRUCT of;
    (void)inst; (void)prev; (void)cmd; (void)show;
    log_file = OpenFile("C:\\VDDPROBE.LOG", &of, OF_READWRITE);
    if (log_file == HFILE_ERROR)
        log_file = OpenFile("C:\\VDDPROBE.LOG", &of, OF_CREATE | OF_READWRITE);
    if (log_file != HFILE_ERROR)
        _llseek(log_file, 0, 2);
    entry = vdd_entry();
    wsprintf(line, "VDDPROBE: VDD entry %04x:%04x", (unsigned)(entry >> 16), (unsigned)entry);
    note();
    if (entry && cmd && (cmd[0] == '/' || cmd[0] == '-') && (cmd[1] == 'M' || cmd[1] == 'm')) {
        monitor(0x85, cmd + 2);
        monitor(0x8085, cmd + 2);
    } else if (entry) {
        one("85h", 0x85, 1, 0x4A, 0);
        one("8085h", 0x8085, 1, 0x4A, 0);
        one("BFh", 0xBF, 1, 0x4A, 0);
        one("BFh", 0xBF, 1, 0x4A, 0x25F);
        one("BFh", 0xBF, 1, 0, 0);
        one("BFh", 0xBF, 0, 0x4A, 0);
        one("8Dh", 0x8D, 0, 0, 0);
        one("C0h", 0xC0, 1, 0x4A, 0);
        if (cmd && (cmd[0] == '/' || cmd[0] == '-') && (cmd[1] == 'A' || cmd[1] == 'a'))
            replay();
    }
    lstrcpy(line, "VDDPROBE: done");
    note();
    if (log_file != HFILE_ERROR)
        _lclose(log_file);
    return 0;
}
