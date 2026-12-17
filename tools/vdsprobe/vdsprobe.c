/* VDSPROBE.EXE - a Windows 3.1/9x program (Win16) that asks for the
 * Virtual DMA Services the way ES1688.DRV's LibMain does (INT 4Bh
 * AX=8102h, BX and ES:DI pointing at two buffers filled with A5h) and
 * logs what comes back to C:\VDSPROBE.LOG: all registers, CF, the bytes
 * of the buffers that changed, and the BIOS data byte 40:7Bh (bit 5 =
 * VDS present). Then the same with BX and ES:DI zero. For comparing
 * Windows 98 SE with win98rw (docs/plan/vxd.md, G09b). It also logs what
 * GlobalAlloc leaves in AX and DX for a fixed and a moveable block.
 * Built with Open Watcom (mk/win16.mk).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <i86.h>

static unsigned long ra, rb, rc, rd, rs, rdi_, rfl;
static unsigned short res;
static unsigned char buf[2][32];
static HFILE log_file = HFILE_ERROR;
static char line[200];
extern unsigned short _near _0040H;
#pragma aux _0040H "__0040H"

static void note(void)
{
    if (log_file != HFILE_ERROR) {
        _lwrite(log_file, line, lstrlen(line));
        _lwrite(log_file, "\r\n", 2);
    }
}

static void vds(unsigned long a, int ptrs)
{
    unsigned short bseg = ptrs ? FP_SEG((void far *)buf[0]) : 0, boff = ptrs ? FP_OFF((void far *)buf[0]) : 0;
    unsigned short b2 = ptrs ? FP_OFF((void far *)buf[1]) : 0;
    ra = a;
    _asm {
        .386
        push es
        push si
        push di
        push bp
        mov es, bseg
        movzx edi, boff
        movzx ebx, b2
        mov esi, 12345678h
        mov ecx, 0ABCD0000h
        mov edx, 0DCBA0000h
        mov eax, ra
        clc
        int 4Bh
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

static void one(const char *what, unsigned long a, int ptrs)
{
    int i, k;
    for (k = 0; k < 2; k++)
        for (i = 0; i < sizeof buf[0]; i++)
            buf[k][i] = 0xA5;
    vds(a, ptrs);
    wsprintf(line, "VDSPROBE: %s in eax=%lx: eax=%lx ebx=%lx ecx=%lx edx=%lx esi=%lx edi=%lx es=%x cf=%d",
             (LPSTR)what, a, ra, rb, rc, rd, rs, rdi_, res, (int)(rfl & 1));
    note();
    for (k = 0; k < 2; k++) {
        int changed = 0;
        char *p = line;
        for (i = 0; i < sizeof buf[0]; i++)
            if (buf[k][i] != 0xA5)
                changed = 1;
        if (!changed)
            continue;
        p += wsprintf(p, "VDSPROBE:   %s:", (LPSTR)(k ? "BX" : "ES:DI"));
        for (i = 0; i < sizeof buf[0]; i++)
            p += wsprintf(p, " %02x", buf[k][i]);
        note();
    }
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    OFSTRUCT of;
    unsigned char far *bda = (unsigned char far *)MK_FP((unsigned short)&_0040H, 0);
    (void)inst; (void)prev; (void)cmd; (void)show;
    log_file = OpenFile("C:\\VDSPROBE.LOG", &of, OF_READWRITE);
    if (log_file == HFILE_ERROR)
        log_file = OpenFile("C:\\VDSPROBE.LOG", &of, OF_CREATE | OF_READWRITE);
    if (log_file != HFILE_ERROR)
        _llseek(log_file, 0, 2);
    wsprintf(line, "VDSPROBE: 40:7Bh = %02x, Windows version %lx, flags %lx", bda[0x7B], GetVersion(), GetWinFlags());
    note();
    {   /* KERNEL's GlobalAlloc: AX and DX for a fixed and a moveable block */
        static const unsigned short fl[2] = { 0x2040, 0x0042 };
        int i;
        for (i = 0; i < 2; i++) {
            unsigned short ax_, dx_, flg = fl[i];
            static HGLOBAL (FAR PASCAL *ga)(UINT, DWORD);
            ga = GlobalAlloc;
            _asm {
                mov ax, flg
                push ax
                xor ax, ax
                push ax
                mov ax, 7Eh
                push ax
                mov dx, 0BEEFh
                call dword ptr ga
                mov ax_, ax
                mov dx_, dx
            }
            wsprintf(line, "VDSPROBE: GlobalAlloc(%x, 7e): ax=%x dx=%x", flg, ax_, dx_);
            note();
        }
    }
    one("8102h with buffers", 0x8102, 1);
    one("8102h", 0x8102, 0);
    lstrcpy(line, "VDSPROBE: done");
    note();
    if (log_file != HFILE_ERROR)
        _lclose(log_file);
    return 0;
}
