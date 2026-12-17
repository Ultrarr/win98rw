/* VDDPROBE.EXE - a Windows 3.1/9x program (Win16) that calls the VDD's
 * protected-mode API (INT 2Fh AX=1684h BX=000Ah) the way ATI's BASE
 * display driver does on a Rage Pro, and logs the registers it gets back
 * to C:\VDDPROBE.LOG: function 85h (VDD_GET_DISPLAY_CONFIG, ECX = 4Ah)
 * and function BFh with the register values the driver leaves (EBX = 1,
 * ECX = 4Ah, EDX = 0 or 25Fh). ES:DI points at a buffer filled with
 * A5h; the log lists the bytes that changed. For comparing Windows 98 SE
 * with win98rw (docs/plan/display.md, C06d).
 * Built with Open Watcom (mk/win16.mk).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <i86.h>

static unsigned long ra, rb, rc, rd, rs, rdi_, rfl;
static unsigned short res;
static unsigned long entry;                 /* the VDD's entry, seg:off */
static unsigned char buf[256];
static HFILE log_file = HFILE_ERROR;
static char line[200];

static void note(void)
{
    if (log_file != HFILE_ERROR) {
        _lwrite(log_file, line, lstrlen(line));
        _lwrite(log_file, "\r\n", 2);
    }
}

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
        mov esi, 12345678h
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
    if (entry) {
        one("85h", 0x85, 1, 0x4A, 0);
        one("BFh", 0xBF, 1, 0x4A, 0);
        one("BFh", 0xBF, 1, 0x4A, 0x25F);
        one("BFh", 0xBF, 1, 0, 0);
        one("BFh", 0xBF, 0, 0x4A, 0);
        one("8Dh", 0x8D, 0, 0, 0);
        one("C0h", 0xC0, 1, 0x4A, 0);
    }
    lstrcpy(line, "VDDPROBE: done");
    note();
    if (log_file != HFILE_ERROR)
        _lclose(log_file);
    return 0;
}
