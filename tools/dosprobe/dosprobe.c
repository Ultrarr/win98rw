/* DOSPROBE.EXE - a Windows 3.1/9x program (Win16) that logs what KERNEL
 * does with DOS memory from GlobalDOSAlloc: the selector and paragraph it
 * returns, GlobalSize, GlobalFlags, GlobalHandle and GlobalLock on that
 * selector, and whether GlobalFree (not GlobalDOSFree) gives the memory
 * back: each pass takes 1000-byte blocks until GlobalDOSAlloc fails and
 * frees them, so the next pass gets as many again only if the memory came
 * back (Windows 98 SE: 474 each time). The largest free DOS block (DPMI
 * 0100h with BX = FFFFh) is logged too; SE answers 0 there to a Win16
 * program.
 * This is what the Yamaha DS-XG driver YDSXG.DRV does when its MIDI side
 * starts: hundreds of small GlobalDOSAlloc blocks, one kept and page
 * locked, the others released with GlobalFree (docs/plan/directx.md, F01).
 * The log goes to C:\DOSPROBE.LOG (appended). Built with Open Watcom
 * (mk/win16.mk). For comparing Windows 98 SE with win98rw.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

DWORD FAR PASCAL GlobalDOSAlloc(DWORD);
UINT FAR PASCAL GlobalDOSFree(UINT);

#define MAXB 1200
static HFILE log_file = HFILE_ERROR;
static char line[200];
static UINT sel[MAXB];

static void note(void)
{
    if (log_file != HFILE_ERROR) {
        _lwrite(log_file, line, lstrlen(line));
        _lwrite(log_file, "\r\n", 2);
    }
}

/* the largest free DOS block, in paragraphs (DPMI 0100h fails with it in BX) */
static unsigned largest(void)
{
    unsigned short r;
    _asm {
        mov ax, 0100h
        mov bx, 0FFFFh
        int 31h
        mov r, bx
    }
    return r;
}

/* n blocks of size bytes until GlobalDOSAlloc fails; returns how many */
static int grab(DWORD size)
{
    int n = 0;
    while (n < MAXB) {
        DWORD r = GlobalDOSAlloc(size);
        if (!r)
            break;
        sel[n++] = LOWORD(r);
    }
    return n;
}

static void pass(const char *how, DWORD size)
{
    int i, n, fails = 0;
    unsigned before = largest(), held, after;
    n = grab(size);
    held = largest();
    for (i = 0; i < n; i++) {
        UINT r = lstrcmp(how, "GlobalFree") == 0 ? (UINT)GlobalFree((HGLOBAL)sel[i]) : GlobalDOSFree(sel[i]);
        if (r)
            fails++;
    }
    after = largest();
    wsprintf(line, "DOSPROBE: %u-byte blocks: %d taken, largest free block %u -> %u -> %u paragraphs after %s, %d returned nonzero",
             (unsigned)size, n, before, held, after, (LPSTR)how, fails);
    note();
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    OFSTRUCT of;
    DWORD r;
    UINT s;
    (void)inst; (void)prev; (void)cmd; (void)show;
    log_file = OpenFile("C:\\DOSPROBE.LOG", &of, OF_READWRITE);
    if (log_file == HFILE_ERROR)
        log_file = OpenFile("C:\\DOSPROBE.LOG", &of, OF_CREATE | OF_READWRITE);
    if (log_file != HFILE_ERROR)
        _llseek(log_file, 0, 2);
    wsprintf(line, "DOSPROBE: Windows version %lx, largest free DOS block %u paragraphs", GetVersion(), largest());
    note();

    /* one block: what KERNEL says about its selector */
    r = GlobalDOSAlloc(1000);
    s = LOWORD(r);
    wsprintf(line, "DOSPROBE: GlobalDOSAlloc(1000) -> paragraph %04x selector %04x", HIWORD(r), s);
    note();
    if (r) {
        DWORD h = GlobalHandle(s);
        DWORD lk = (DWORD)GlobalLock((HGLOBAL)s);
        wsprintf(line, "DOSPROBE: GlobalSize %lu, GlobalFlags %04x, GlobalHandle %08lx, GlobalLock %08lx",
                 GlobalSize((HGLOBAL)s), GlobalFlags((HGLOBAL)s), h, lk);
        note();
        GlobalUnlock((HGLOBAL)s);
        wsprintf(line, "DOSPROBE: GlobalPageLock %u, GlobalPageUnlock %u", GlobalPageLock((HGLOBAL)s),
                 GlobalPageUnlock((HGLOBAL)s));
        note();
        wsprintf(line, "DOSPROBE: GlobalFree -> %04x, GlobalSize after %lu", (UINT)GlobalFree((HGLOBAL)s),
                 GlobalSize((HGLOBAL)s));
        note();
    }

    pass("GlobalFree", 1000);
    pass("GlobalFree", 1000);           /* the same again: nothing lost */
    pass("GlobalDOSFree", 1000);
    wsprintf(line, "DOSPROBE: done, largest free DOS block %u paragraphs", largest());
    note();
    if (log_file != HFILE_ERROR)
        _lclose(log_file);
    return 0;
}
