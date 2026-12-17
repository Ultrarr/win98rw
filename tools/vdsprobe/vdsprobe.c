/* VDSPROBE.EXE - a Windows 3.1/9x program (Win16) that asks for the
 * Virtual DMA Services the way ES1688.DRV's LibMain does (INT 4Bh
 * AX=8102h, BX and ES:DI pointing at two buffers filled with A5h) and
 * logs what comes back to C:\VDSPROBE.LOG: all registers, CF, the bytes
 * of the buffers that changed, and the BIOS data byte 40:7Bh (bit 5 =
 * VDS present). Then the same with BX and ES:DI zero. For comparing
 * Windows 98 SE with win98rw (docs/plan/vxd.md, G09b). It also logs what
 * GlobalAlloc leaves in AX and DX for a fixed and a moveable block, and
 * what the ESS AudioDrive VxD's API gives ES1688.DRV (see aud()).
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

/* The ESS AudioDrive VxD's protected-mode API (device 33F6h), as
 * ES1688.DRV calls it after DRV_OPEN: EAX = 1, EDX = 0 (version, ECX = 2),
 * then EDX = 1 with ES:BX = a 32-byte buffer and ECX = the devnode (from
 * the command line in hex, else HKEY_DYN_DATA).
 * Logs the registers and the buffer. */
static unsigned char abuf[64];
static unsigned char ablk[0x222];          /* the driver passes such a block at DS:SI */
static unsigned long devnode;

/* KERNEL's registry calls of Windows 95/98 (by ordinal, mk/win16.mk) */
extern long FAR PASCAL K_RegOpenKey(unsigned long, LPCSTR, unsigned long FAR *);
extern long FAR PASCAL K_RegEnumKey(unsigned long, unsigned long, LPSTR, unsigned long);
extern long FAR PASCAL K_RegQueryValueEx(unsigned long, LPCSTR, unsigned long FAR *, unsigned long FAR *,
                                         LPBYTE, unsigned long FAR *);
extern long FAR PASCAL K_RegCloseKey(unsigned long);

static unsigned long hexval(LPCSTR p)
{
    unsigned long v = 0;
    for (; *p; p++) {
        char c = *p;
        if (c >= '0' && c <= '9') v = v << 4 | (c - '0');
        else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'f') v = v << 4 | ((c | 0x20) - 'a' + 10);
        else break;
    }
    return v;
}

/* The CONFIGMG devnode of ROOT\*ESS1681\0000: the key under
 * HKEY_DYN_DATA\Config Manager\Enum whose HardWareKey names it */
static unsigned long find_devnode(void)
{
    unsigned long en, k, i, n, type;
    static char name[64], hw[128];
    if (K_RegOpenKey(0x80000006UL, "Config Manager\\Enum", &en))
        return 0;
    for (i = 0; !K_RegEnumKey(en, i, name, sizeof name); i++) {
        if (K_RegOpenKey(en, name, &k))
            continue;
        n = sizeof hw;
        hw[0] = 0;
        if (!K_RegQueryValueEx(k, "HardWareKey", NULL, &type, (LPBYTE)hw, &n) && !lstrcmpi(hw, "ROOT\\*ESS1681\\0000")) {
            K_RegCloseKey(k);
            K_RegCloseKey(en);
            return hexval(name);
        }
        K_RegCloseKey(k);
    }
    K_RegCloseKey(en);
    return 0;
}

static void aud(void)
{
    unsigned short s = 0, o = 0, i, k;
    unsigned long entry;
    _asm {
        push es
        push di
        xor di, di
        mov es, di
        mov ax, 1684h
        mov bx, 33F6h
        int 2Fh
        mov s, es
        mov o, di
        pop di
        pop es
    }
    entry = (unsigned long)s << 16 | o;
    if (!devnode)
        devnode = find_devnode();
    wsprintf(line, "VDSPROBE: devnode of ROOT\\*ESS1681\\0000: %lx", devnode);
    note();
    wsprintf(line, "VDSPROBE: AUDDRV entry %04x:%04x", s, o);
    note();
    if (!entry)
        return;
    for (k = 0; k < 2; k++) {
        unsigned short bseg = FP_SEG((void far *)abuf), boff = FP_OFF((void far *)abuf);
        unsigned long kk = k;
        /* as ES1688.DRV: the buffer zeroed but for A7h in its first byte */
        for (i = 0; i < sizeof abuf; i++)
            abuf[i] = k ? 0 : 0xA5;
        if (k)
            abuf[0] = 0xA7;
        _asm {
            .386
            push es
            push si
            push di
            push bp
            mov es, bseg
            movzx ebx, boff
            mov eax, 1
            mov ecx, kk
            xor ecx, 1
            shl ecx, 1
            cmp kk, 1
            jne short nodn
            mov ecx, devnode
        nodn:
            mov edx, kk
            mov esi, offset ablk
            and esi, 0FFFFh
            xor edi, edi
            clc
            call dword ptr entry
            pushfd
            pop dword ptr rfl
            mov ra, eax
            mov rb, ebx
            mov rc, ecx
            mov rd, edx
            pop bp
            pop di
            pop si
            pop es
        }
        wsprintf(line, "VDSPROBE: AUDDRV EDX=%lx: eax=%lx ebx=%lx ecx=%lx edx=%lx cf=%d", kk, ra, rb, rc, rd, (int)(rfl & 1));
        note();
        for (i = 0; i < sizeof abuf; i += 16) {
            char *p = line;
            p += wsprintf(p, "VDSPROBE:   +%02x:", i);
            for (o = 0; o < 16; o++)
                p += wsprintf(p, " %02x", abuf[i + o]);
            note();
        }
        for (i = 0; i < sizeof ablk; i += 16) {    /* what changed in the DS:SI block */
            char *p = line;
            int ch = 0;
            for (o = 0; o < 16 && i + o < sizeof ablk; o++)
                if (ablk[i + o])
                    ch = 1;
            if (!ch)
                continue;
            p += wsprintf(p, "VDSPROBE:   DS:SI+%03x:", i);
            for (o = 0; o < 16 && i + o < sizeof ablk; o++)
                p += wsprintf(p, " %02x", ablk[i + o]);
            note();
        }
    }
}

/* KERNEL's selector calls as ES1688.DRV makes them after its GlobalAlloc
 * (AllocSelector(0), then PrestoChangoSelector with source 0 into the
 * new selector): AX, DX and ES that each leaves, DX and ES preset to
 * BEEFh and the data segment */
static unsigned short w2(void FAR *fn, unsigned short a, unsigned short b, int two)
{
    unsigned short ax_, dx_, es_;
    _asm {
        push es
        cmp two, 0
        je one_arg
        push a
    one_arg:
        push b
        mov dx, 0BEEFh
        push ds
        pop es
        call dword ptr fn
        mov ax_, ax
        mov dx_, dx
        mov es_, es
        pop es
    }
    wsprintf(line, "VDSPROBE: %s(%x%s%x): ax=%x dx=%x es=%x", two ? "PrestoChangoSelector" : "AllocSelector",
             two ? a : b, two ? ", " : "", two ? b : 0, ax_, dx_, es_);
    if (!two)
        wsprintf(line, "VDSPROBE: AllocSelector(%x): ax=%x dx=%x es=%x", b, ax_, dx_, es_);
    note();
    return ax_;
}

static void sels(void)
{
    unsigned short s1, s2, h;
    h = (unsigned short)GlobalAlloc(0x2040, 0x7E);
    s1 = w2((void FAR *)AllocSelector, 0, 0, 0);
    w2((void FAR *)PrestoChangoSelector, 0, s1, 1);
    wsprintf(line, "VDSPROBE: after it: base %lx limit %lx", GetSelectorBase(s1), GetSelectorLimit(s1));
    note();
    s2 = w2((void FAR *)AllocSelector, 0, 0, 0);
    w2((void FAR *)PrestoChangoSelector, h, s2, 1);
    wsprintf(line, "VDSPROBE: h %x: base %lx limit %lx; copy %x: base %lx limit %lx", h, GetSelectorBase(h | 1),
             GetSelectorLimit(h | 1), s2, GetSelectorBase(s2), GetSelectorLimit(s2));
    note();
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    OFSTRUCT of;
    unsigned char far *bda = (unsigned char far *)MK_FP((unsigned short)&_0040H, 0);
    (void)inst; (void)prev; (void)show;
    devnode = hexval(cmd);          /* VDSPROBE [devnode in hex] */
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
    sels();
    aud();
    one("8102h with buffers", 0x8102, 1);
    one("8102h", 0x8102, 0);
    lstrcpy(line, "VDSPROBE: done");
    note();
    if (log_file != HFILE_ERROR)
        _lclose(log_file);
    return 0;
}
