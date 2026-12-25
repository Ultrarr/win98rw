/* LFNPROBE.EXE - a Windows 3.1/9x program (Win16) that logs what INT 21h
 * AX=71xxh, the long file name functions, answers to 16-bit Windows code
 * on Windows 98 and win98rw (docs/cleanroom/win16-thunks.md, "Long file
 * names"). Every line is
 *   LFN <group> <case>: <results>
 * and goes to C:\LFNPROBE.LOG and to port E9h, the emulator's debug
 * console. It works in C:\LFNPROBE.TMP, which it makes and removes. With /C
 * each line in turn is checked against lfnref.h (mkref.py), what Windows
 * 98 SE logged (and for the known differences what win98rw answers), ending
 * "LFNPROBE: PASS" or "LFNPROBE: FAIL"; the exit code is 0 or 1.
 * In the log %T is C:\LFNPROBE.TMP and %L is %T\Long Directory Name.
 * Built with Open Watcom (mk/win16.mk).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <string.h>
#include "lfnref.h"

void FAR PASCAL DOS3Call(void);     /* registers in and out */

static HFILE log_file = HFILE_ERROR;
static char line[700];
static int check, bad, known, lines;     /* lines: as many as in lfnref.h so far */

static void put(const char *s)
{
    int n = lstrlen(s), i;
    if (log_file != HFILE_ERROR) {
        _lwrite(log_file, s, n);
        _lwrite(log_file, "\r\n", 2);
    }
    for (i = 0; i <= n; i++) {
        char c = i < n ? s[i] : '\n';
        _asm {
            mov dx, 0E9h
            mov al, c
            out dx, al
        }
    }
}

#define DIR "C:\\LFNPROBE.TMP"
#define LONGD DIR "\\Long Directory Name"
#define FILE1 LONGD "\\First long file.text"

/* one name in the line made short */
static void shorten(const char *name, const char *mark)
{
    int n = lstrlen(name);
    char *p;
    while ((p = strstr(line, name)) != NULL) {
        memcpy(p, mark, 2);
        memmove(p + 2, p + n, lstrlen(p + n) + 1);
    }
}

static void note(void)
{
    static int at;
    const int n = sizeof refs / sizeof refs[0];
    shorten(LONGD, "%L");
    shorten(DIR, "%T");
    put(line);
    if (!check)
        return;
    if (at < n && lstrcmp(refs[at].se, line) == 0)
        ;
    else if (at < n && refs[at].ours && lstrcmp(refs[at].ours, line) == 0)
        known++;
    else {
        bad++;
        put("LFNPROBE: the line above differs from Windows 98");
    }
    at++;
    lines = at == n;
}

/* one INT 21h: DS:DX = DS:SI = p, or q for the one the call does not take
 * its name from; ES:DI = q. DI is di instead where q is 0 */
struct r {
    WORD ax, bx, cx, dx, si, di, ds, es, cf;
};
static struct r r;

static void i21(void)
{
    struct r FAR *p = &r;
    _asm {
        push ds
        push es
        push si
        push di
        push bp
        les di, p
        push es
        push di
        mov ax, es:[di]
        mov bx, es:[di+2]
        mov cx, es:[di+4]
        mov dx, es:[di+6]
        mov si, es:[di+8]
        push word ptr es:[di+10]
        push word ptr es:[di+14]
        mov ds, es:[di+12]
        pop es
        pop di
        stc
        int 21h
        mov bp, sp
        push ds
        push di
        push bx
        lds bx, [bp]
        mov [bx], ax
        pop ax
        mov [bx+2], ax
        mov [bx+4], cx
        mov [bx+6], dx
        mov [bx+8], si
        pop ax
        mov [bx+10], ax
        pop ax
        mov [bx+12], ax
        mov [bx+14], es
        sbb ax, ax
        mov [bx+16], ax
        add sp, 4
        pop bp
        pop di
        pop si
        pop es
        pop ds
    }
}

/* a name in DS:DX */
static WORD dx_(WORD ax, LPCSTR p)
{
    r.ax = ax;
    r.ds = SELECTOROF(p);
    r.dx = OFFSETOF(p);
    i21();
    return r.cf ? r.ax : 0;
}

static WORD bx, cx, dx, si, di;     /* what the next call gets */
static void regs(void) { r.bx = bx; r.cx = cx; r.dx = dx; r.si = si; r.di = di; r.es = r.ds = 0; }
static void zero(void) { bx = cx = dx = si = di = 0; }

static char buf[400];

static char *res(void)
{
    static char b[8][12];
    static int k;
    char *p = b[k++ & 7];
    if (r.cf)
        wsprintf(p, "error %x", r.ax);
    else
        lstrcpy(p, "ok");
    return p;
}

/* functions with a name in DS:DX and nothing to return */
static void named(const char *grp, WORD ax, LPCSTR p)
{
    regs();
    dx_(ax, p);
    wsprintf(line, "LFN %s [%s]: %s", (LPSTR)grp, (LPSTR)p, (LPSTR)res());
    note();
}

/* the same through KERNEL's DOS3Call: 7139h, then 713Ah twice */
static void dos3(void)
{
    static char name[] = LONGD "\\Made by DOS3Call";
    static const WORD fns[] = { 0x7139, 0x713A, 0x713A };
    int i;
    for (i = 0; i < 3; i++) {
        WORD a = fns[i], c;
        LPSTR p = name;
        FARPROC dos = (FARPROC)DOS3Call;
        _asm {
            push ds
            mov ax, a
            lds dx, p
            call dword ptr dos
            pop ds
            mov a, ax
            sbb ax, ax
            mov c, ax
        }
        if (c)
            wsprintf(line, "LFN DOS3Call %x: error %x", fns[i], a);
        else
            wsprintf(line, "LFN DOS3Call %x: ok", fns[i]);
        note();
    }
}

/* 716Ch: mode BX, attributes CX, action DX; the handle or 0 */
static WORD opened(WORD fn, LPCSTR p, WORD mode, WORD attr, WORD act, int keep)
{
    WORD h;
    zero();
    regs();
    r.ax = fn;
    r.bx = mode;
    r.cx = attr;
    r.dx = act;
    r.ds = SELECTOROF(p);
    r.si = OFFSETOF(p);
    r.di = 1;
    i21();
    if (r.cf)
        wsprintf(line, "LFN open %x [%s] %x %x %x: %s", fn, (LPSTR)p, mode, attr, act, (LPSTR)res());
    else
        wsprintf(line, "LFN open %x [%s] %x %x %x: ok %s, did %u", fn, (LPSTR)p, mode, attr, act,
                 (LPSTR)(r.ax >= 5 && r.ax < 256 ? "handle" : "no handle"), r.cx);
    note();
    if (r.cf)
        return 0;
    h = r.ax;
    if (!keep) {
        r.ax = 0x3E00;
        r.bx = h;
        i21();
        return 0;
    }
    return h;
}

/* the 318-byte find data record */
#pragma pack(1)
struct fd {
    DWORD attr, ct[2], at[2], wt[2], hi, lo, res[2];
    char name[260], alt[14];
};
#pragma pack()
static struct fd fd;

/* DOS time 6821h, date 2A23h, 101 * 10 ms as a FILETIME (71A7h) */
static unsigned __int64 base;

/* a FILETIME in ms after base: the time zones of two systems differ */
static long after(const DWORD FAR *t)
{
    unsigned __int64 v = (unsigned __int64)t[1] << 32 | t[0];
    return (long)((__int64)(v - base) / 10000);
}

static WORD find1(LPCSTR p, WORD attrs, WORD fmt)
{
    _fmemset(&fd, 0x5A, sizeof fd);
    zero();
    regs();
    r.cx = attrs;
    r.si = fmt;
    r.es = SELECTOROF(&fd);
    r.di = OFFSETOF(&fd);
    dx_(0x714E, p);
    return r.cf ? 0 : r.ax;
}

static int find2(WORD h, WORD fmt)
{
    _fmemset(&fd, 0x5A, sizeof fd);
    zero();
    regs();
    r.ax = 0x714F;
    r.bx = h;
    r.si = fmt;
    r.es = SELECTOROF(&fd);
    r.di = OFFSETOF(&fd);
    i21();
    return !r.cf;
}

static void find_end(WORD h)
{
    zero();
    regs();
    r.ax = 0x71A1;
    r.bx = h;
    i21();
}

static void entry(void)
{
    wsprintf(line + lstrlen(line), " <%s|%s|%lx|%lu|%x>", (LPSTR)fd.name, (LPSTR)fd.alt, fd.attr, fd.lo, r.cx);
}

/* all a pattern finds, in the order of the directory */
static void search(LPCSTR p, WORD attrs)
{
    WORD h = find1(p, attrs, 1);
    int n = 0;
    wsprintf(line, "LFN find [%s] %x: %s", (LPSTR)p, attrs, (LPSTR)res());
    if (h) {
        do {
            if (lstrlen(line) < 500)
                entry();
        } while (++n < 12 && find2(h, 1));
        if (n < 12)
            wsprintf(line + lstrlen(line), " then %s", (LPSTR)res());
        find_end(h);
    }
    note();
}

/* 7160h */
static void path(LPCSTR p, WORD how)
{
    _fmemset(buf, 0, sizeof buf);
    zero();
    regs();
    r.ax = 0x7160;
    r.cx = how;
    r.ds = SELECTOROF(p);
    r.si = OFFSETOF(p);
    r.es = SELECTOROF(buf);
    r.di = OFFSETOF(buf);
    i21();
    wsprintf(line, "LFN path %x [%s]: %s [%s]", how, (LPSTR)p, (LPSTR)res(), (LPSTR)(r.cf ? "" : buf));
    note();
}

static void curdir(WORD fn, WORD drive)
{
    _fmemset(buf, 0, sizeof buf);
    zero();
    regs();
    r.ax = fn;
    r.dx = drive;
    r.ds = SELECTOROF(buf);
    r.si = OFFSETOF(buf);
    i21();
    wsprintf(line, "LFN curdir %x %u: %s [%s]", fn, drive, (LPSTR)res(), (LPSTR)(r.cf ? "" : buf));
    note();
}

/* 7143h */
static void attr(LPCSTR p, WORD fn, WORD c, WORD d, WORD s)
{
    DWORD size;
    regs();
    r.bx = fn;
    r.cx = c;
    r.di = d;
    r.si = s;
    dx_(0x7143, p);
    switch (r.cf ? 99 : fn) {
    case 0:
        wsprintf(buf, "%x", r.cx);
        break;
    case 2:
        size = MAKELONG(r.ax, r.dx);
        /* the size of a cluster is the disk's business */
        lstrcpy(buf, size >= 512 && size <= 65536L && !(size & (size - 1)) ? "a cluster" : size ? "?" : "0");
        break;
    case 4:
        wsprintf(buf, "%x %x", r.cx, r.di);
        break;
    case 6:
        wsprintf(buf, "%x", r.di);
        break;
    case 8:
        wsprintf(buf, "%x %x %x", r.cx, r.di, r.si);
        break;
    default:
        buf[0] = 0;
    }
    wsprintf(line, "LFN attr %u [%s] %x %x %x: %s %s", fn, (LPSTR)p, c, d, s, (LPSTR)res(), (LPSTR)buf);
    note();
}

static void volume(LPCSTR p, WORD size)
{
    _fmemset(buf, 0, sizeof buf);
    zero();
    regs();
    r.cx = size;
    r.es = SELECTOROF(buf);
    r.di = OFFSETOF(buf);
    dx_(0x71A0, p);
    if (r.cf)
        buf[0] = 0, r.bx = r.cx = r.dx = 0;
    /* FAT or FAT32: the disk's business */
    if (memcmp(buf, "FAT32", 6) == 0)
        buf[3] = 0;
    wsprintf(line, "LFN volume [%s] %u: %s [%s] flags %x name %u path %u", (LPSTR)p, size, (LPSTR)res(), (LPSTR)buf,
             r.bx, r.cx, r.dx);
    note();
}

static void rename_(LPCSTR a, LPCSTR b)
{
    zero();
    regs();
    r.es = SELECTOROF(b);
    r.di = OFFSETOF(b);
    dx_(0x7156, a);
    wsprintf(line, "LFN rename [%s] [%s]: %s", (LPSTR)a, (LPSTR)b, (LPSTR)res());
    note();
}

/* a small letter of the DOS code page and its capital: e with acute in
 * 437, the Cyrillic ve in 866; the same two in the ANSI code page */
static char low[2] = "\x82", up[2] = "\x90", alow[2], aup[2];

/* those by name, other characters above 7Fh as numbers; ansi: of which
 * code page s is */
static void codes(LPCSTR s, char *out, int ansi)
{
    out[0] = 0;
    for (; *s; s++)
        if (*s == (ansi ? alow : low)[0])
            lstrcat(out, "{e}");
        else if (*s == (ansi ? aup : up)[0])
            lstrcat(out, "{E}");
        else if ((BYTE)*s < 0x80)
            wsprintf(out + lstrlen(out), "%c", *s);
        else
            wsprintf(out + lstrlen(out), "{%02x}", (BYTE)*s);
}

/* 71A8h: 16 bytes of the result, a zero byte as "0", untouched ones as "." */
static void alias(LPCSTR p, WORD how)
{
    static char name[60], out[60];
    int i;
    _fmemset(buf, 0x2E, sizeof buf);
    zero();
    regs();
    r.ax = 0x71A8;
    r.dx = how;
    r.ds = SELECTOROF(p);
    r.si = OFFSETOF(p);
    r.es = SELECTOROF(buf);
    r.di = OFFSETOF(buf);
    i21();
    codes(p, name, !(how & 0x0F));
    buf[16] = 0;
    for (i = 0; i < 16; i++)
        if (!buf[i])
            buf[i] = '0';
    codes(buf, out, !(how & 0xF0));
    wsprintf(line, "LFN alias %x [%s]: %s [%s]", how, (LPSTR)name, (LPSTR)res(), (LPSTR)out);
    note();
}

static void known_time(void)
{
    zero();
    regs();
    r.ax = 0x71A7;
    r.bx = 0x6501;
    r.cx = 0x6821;
    r.dx = 0x2A23;
    r.es = SELECTOROF(&base);
    r.di = OFFSETOF(&base);
    i21();
    /* ms, and the time of day but for the hours */
    wsprintf(line, "LFN convert to FILETIME: %s %lu", (LPSTR)res(), (DWORD)(base / 10000 % 3600000));
    note();
}

static WORD plain_file(LPCSTR p)
{
    zero();
    regs();
    r.ax = 0x716C;
    r.bx = 2;
    r.cx = 0;
    r.dx = 0x12;
    r.ds = SELECTOROF(p);
    r.si = OFFSETOF(p);
    i21();
    if (r.cf)
        return 0;
    r.bx = r.ax;
    r.ax = 0x3E00;
    i21();
    return 1;
}

static void info(WORD h, const char *what)
{
    static DWORD b[13];
    _fmemset(b, 0x5A, sizeof b);
    zero();
    regs();
    r.ax = 0x71A6;
    r.bx = h;
    r.ds = SELECTOROF(b);
    r.dx = OFFSETOF(b);
    i21();
    if (r.cf)
        wsprintf(line, "LFN info %s: %s", (LPSTR)what, (LPSTR)res());
    else
        wsprintf(line, "LFN info %s: ok attr %lx times %d %d %d serial %d size %lu %lu links %lu index %d", (LPSTR)what,
                 b[0], b[2] != 0, b[4] != 0, b[6] != 0, b[7] != 0, b[8], b[9], b[10], b[12] != 0);
    note();
}

static void erase(LPCSTR p, WORD wild, WORD attrs)
{
    zero();
    regs();
    r.si = wild;
    r.cx = attrs;
    dx_(0x7141, p);
    wsprintf(line, "LFN erase [%s] %u %x: %s", (LPSTR)p, wild, attrs, (LPSTR)res());
    note();
}

/* the names a program meets first: that the functions are there */
static void group_volume(void)
{
    volume("C:\\", 32);
    volume("C:\\", 3);
    volume("C:\\", 2);
    volume("C:\\", 0);
    volume("C:", 32);
    volume("c:\\", 32);
    volume("C:\\WINDOWS", 32);
    volume("C:\\WINDOWS\\", 32);
    volume("\\", 32);
    volume("", 32);
    volume("Q:\\", 32);
}

static void group_make(void)
{
    static const WORD first[] = { 0x40, 0x10, 0x20, 0x20, 0x30, 0x42 }, second[] = { 0x42, 0x40, 0x40, 0x42, 0x40, 0x20 };
    WORD h;
    int i;
    named("mkdir", 0x7139, DIR);
    named("mkdir", 0x7139, DIR);
    named("mkdir", 0x7139, LONGD);
    named("mkdir", 0x7139, LONGD);
    named("mkdir", 0x7139, LONGD "\\Second level\\");
    named("mkdir", 0x7139, LONGD "\\Second level");
    named("mkdir", 0x7139, LONGD "/slash separated");
    dos3();
    named("mkdir", 0x7139, DIR "\\No such dir\\New one");
    named("mkdir", 0x7139, DIR "\\What? now");
    named("mkdir", 0x7139, DIR "\\Trailing dots...");
    named("mkdir", 0x7139, "Q:\\New one");
    named("mkdir", 0x7139, "");
    named("mkdir", 0x7139, "C:\\");
    opened(0x716C, FILE1, 2, 0, 0x01, 0);
    opened(0x716C, FILE1, 2, 0, 0x02, 0);
    opened(0x716C, FILE1, 2, 0, 0x00, 0);
    h = opened(0x716C, FILE1, 2, 0x20, 0x10, 1);
    if (h) {
        r.ax = 0x4000;
        r.bx = h;
        r.cx = 11;
        r.ds = SELECTOROF("Hello world");
        r.dx = OFFSETOF("Hello world");
        i21();
        r.ax = 0x3E00;
        r.bx = h;
        i21();
    }
    opened(0x716C, FILE1, 2, 0, 0x10, 0);
    opened(0x716C, FILE1, 2, 0, 0x00, 0);
    opened(0x716C, FILE1, 0, 0, 0x01, 0);
    opened(0x716C, FILE1, 0, 0, 0x11, 0);
    opened(0x716C, DIR "\\LONGDI~1\\firstl~1.tex", 0, 0, 0x01, 0);
    opened(0x716C, DIR "/long directory NAME/FIRST LONG FILE.TEXT", 0, 0, 0x01, 0);
    opened(0x716C, FILE1, 7, 0, 0x01, 0);
    opened(0x716C, FILE1, 0, 0, 0x03, 0);
    opened(0x716C, FILE1, 0, 0, 0x21, 0);
    opened(0x716C, LONGD, 0, 0, 0x01, 0);
    opened(0x716C, LONGD, 0, 0, 0x10, 0);
    opened(0x716C, LONGD "\\", 0, 0, 0x01, 0);
    opened(0x716C, DIR "\\No such dir\\file one", 0, 0, 0x01, 0);
    opened(0x716C, DIR "\\No such dir\\file one", 2, 0, 0x12, 0);
    opened(0x716C, LONGD "\\Wild*card name", 2, 0, 0x12, 0);
    opened(0x716C, LONGD "\\Wild*card name", 0, 0, 0x01, 0);
    opened(0x716C, "", 0, 0, 0x01, 0);
    opened(0x716C, "Q:\\Some long name", 0, 0, 0x01, 0);
    opened(0x716C, LONGD "\\Read only file", 2, 1, 0x12, 0);
    opened(0x716C, LONGD "\\Read only file", 2, 0, 0x01, 0);
    opened(0x716C, LONGD "\\Read only file", 0, 0, 0x01, 0);
    opened(0x716C, LONGD "\\Read only file", 2, 0, 0x12, 0);
    opened(0x716C, LONGD "\\Hidden name.x", 2, 2, 0x12, 0);
    opened(0x716C, LONGD "\\Directory bit", 2, 0x10, 0x12, 0);
    opened(0x716C, LONGD "\\Mixed.Txt", 2, 0, 0x12, 0);
    opened(0x716C, LONGD "\\UPPER.TXT", 2, 0, 0x12, 0);
    opened(0x716C, LONGD "\\First long file.text2", 2, 0, 0x12, 0);
    opened(0x716C, LONGD "\\Dots at end..", 2, 0, 0x12, 0);
    opened(0x716C, LONGD "\\a+b=[c].d,e", 2, 0, 0x12, 0);
    opened(0x71A9, LONGD "\\Served file name", 2, 0, 0x12, 0);
    opened(0x716C, "NUL", 2, 0, 0x01, 0);
    opened(0x716C, LONGD "\\Pipe|name", 2, 0, 0x12, 0);
    opened(0x716C, LONGD "\\Label bit", 2, 0x08, 0x12, 0);
    opened(0x716C, LONGD "\\Bit 40h", 2, 0x40, 0x12, 0);
    opened(0x716C, FILE1, 0, 0, 0x101, 0);
    opened(0x716C, FILE1, 3, 0, 0x01, 0);
    opened(0x716C, FILE1, 4, 0, 0x01, 0);
    opened(0x716C, FILE1, 0x50, 0, 0x01, 0);
    opened(0x716C, FILE1, 0x2040, 0, 0x01, 0);
    opened(0x716C, FILE1, 0x0100, 0, 0x01, 0);
    /* sharing: the first open, then a second one */
    for (i = 0; i < 6; i++) {
        h = opened(0x716C, FILE1, first[i], 0, 0x01, 1);
        opened(0x716C, FILE1, second[i], 0, 0x01, 0);
        r.ax = 0x3E00;
        r.bx = h;
        i21();
    }
    /* what the mode of a new file allows */
    h = opened(0x716C, LONGD "\\Mode of new", 0, 0, 0x12, 1);
    r.ax = 0x4000;
    r.bx = h;
    r.cx = 1;
    r.ds = SELECTOROF(buf);
    r.dx = OFFSETOF(buf);
    i21();
    wsprintf(line, "LFN write to a new file opened for reading: %s", (LPSTR)res());
    note();
    r.ax = 0x3E00;
    r.bx = h;
    i21();
    erase(LONGD "\\Mode of new", 0, 0);
    h = opened(0x716C, FILE1, 0, 0, 0x01, 1);
    info(h, "of a file");
    r.ax = 0x3E00;
    r.bx = h;
    i21();
    info(h, "of a closed handle");
    info(200, "of no handle");
}

static void group_attr(void)
{
    static const WORD fns[] = { 0, 2, 4, 6, 8 };
    int i;
    attr(FILE1, 3, 0x6000, 0x2A21, 0);
    attr(FILE1, 5, 0, 0x2A22, 0);
    attr(FILE1, 7, 0x6821, 0x2A23, 101);
    for (i = 0; i < 5; i++)
        attr(FILE1, fns[i], 0, 0, 0);
    attr(FILE1, 1, 0x21, 0, 0);
    attr(FILE1, 0, 0, 0, 0);
    attr(FILE1, 3, 0x6001, 0x2A21, 0);
    attr(FILE1, 1, 0x00, 0, 0);
    attr(FILE1, 0, 0, 0, 0);
    attr(FILE1, 1, 0x20, 0, 0);
    attr(FILE1, 1, 0x30, 0, 0);
    attr(FILE1, 1, 0x40, 0, 0);
    attr(FILE1, 0, 0, 0, 0);
    attr(FILE1, 1, 0x20, 0, 0);
    attr(FILE1, 9, 0, 0, 0);
    attr(LONGD, 0, 0, 0, 0);
    attr(LONGD, 1, 0x10, 0, 0);
    attr(LONGD, 1, 0x02, 0, 0);
    attr(LONGD, 0, 0, 0, 0);
    attr(LONGD, 1, 0x00, 0, 0);
    attr(LONGD, 2, 0, 0, 0);
    attr(LONGD "\\UPPER.TXT", 2, 0, 0, 0);
    attr(LONGD, 3, 0x6000, 0x2A21, 0);
    attr(LONGD "\\", 0, 0, 0, 0);
    attr("C:\\", 0, 0, 0, 0);
    attr(LONGD "\\Missing file name", 0, 0, 0, 0);
    attr(LONGD "\\Missing file name", 1, 0, 0, 0);
    attr(LONGD "\\Missing file name", 4, 0, 0, 0);
    attr(DIR "\\Missing dir name\\x", 0, 0, 0, 0);
    attr(LONGD "\\First*", 0, 0, 0, 0);
    attr("Q:\\x", 0, 0, 0, 0);
    attr("", 0, 0, 0, 0);
    attr("C:\\", 4, 0, 0, 0);
    attr("C:\\", 2, 0, 0, 0);
    attr("C:\\", 1, 2, 0, 0);
    attr(LONGD, 4, 0, 0, 0);
    attr(LONGD "\\Read only file", 3, 0x6001, 0x2A21, 0);
    attr(LONGD "\\Read only file", 4, 0, 0, 0);
    attr(FILE1, 3, 0xFFFF, 0xFFFF, 0);
    attr(FILE1, 7, 0x6821, 0x2A23, 200);
}

static void group_find(void)
{
    WORD h, i;
    search(LONGD "\\*", 0x16);
    search(LONGD "\\*.*", 0x07);
    search(LONGD "\\*.*", 0x00);
    search(LONGD "\\*", 0x1010);
    search(LONGD "\\*", 0x0217);
    search(LONGD "\\*", 0x0101);
    search(LONGD "\\*~1*", 0x00);
    search(LONGD "\\first long file.TEXT", 0x00);
    search(LONGD "\\FIRSTL~1.TEX", 0x00);
    search(LONGD "\\*.txt", 0x00);
    search(LONGD "\\*.zip", 0x00);
    search(LONGD "\\", 0x10);
    search(LONGD, 0x10);
    search(LONGD, 0x00);
    search(DIR "\\Missing dir name\\*", 0x00);
    search("Q:\\*", 0x00);
    search("C:\\LFNPROBE.TMP", 0x10);
    h = find1("C:\\*", 0x0808, 1);
    wsprintf(line, "LFN find label: %s", (LPSTR)res());
    note();
    if (h)
        find_end(h);
    search("", 0x00);
    h = find1(FILE1, 0, 0);
    wsprintf(line, "LFN times FILETIME: %s %ld %ld %ld", (LPSTR)res(), after(fd.ct), after(fd.at), after(fd.wt));
    note();
    if (h)
        find_end(h);
    h = find1(FILE1, 0, 1);
    wsprintf(line, "LFN times DOS: %s %lx:%lx %lx:%lx %lx:%lx size %lu:%lu", (LPSTR)res(), fd.ct[1], fd.ct[0], fd.at[1],
             fd.at[0], fd.wt[1], fd.wt[0], fd.hi, fd.lo);
    note();
    if (h) {
        find2(h, 1);
        wsprintf(line, "LFN find next at the end: %s", (LPSTR)res());
        note();
        find2(h, 1);
        wsprintf(line, "LFN find next after the end: %s", (LPSTR)res());
        note();
        find_end(h);
        wsprintf(line, "LFN find close: %s", (LPSTR)res());
        note();
        find_end(h);
        wsprintf(line, "LFN find close again: %s", (LPSTR)res());
        note();
        find2(h, 1);
        wsprintf(line, "LFN find next on a closed handle: %s", (LPSTR)res());
        note();
    }
    for (i = 2; i; i <<= 1) {
        h = find1(FILE1, 0, i);
        wsprintf(line, "LFN find with SI=%x: %s", i, (LPSTR)res());
        note();
        if (h)
            find_end(h);
    }
}

static void group_curdir(void)
{
    named("chdir", 0x713B, LONGD);
    curdir(0x7147, 0);
    curdir(0x7147, 3);
    curdir(0x4700, 0);
    curdir(0x7147, 17);
    curdir(0x7147, 60);
    opened(0x716C, "first long file.text", 0, 0, 0x01, 0);
    opened(0x716C, "C:Mixed.txt", 0, 0, 0x01, 0);
    path("first long file.text", 0);
    path("first long file.text", 1);
    path("firstl~1.tex", 2);
    path("..\\longdi~1\\.\\Mixed.txt", 0);
    path(".", 2);
    path("C:", 2);
    path("", 0);
    named("chdir", 0x713B, "..");
    curdir(0x7147, 0);
    named("chdir", 0x713B, "Long Directory Name\\Second level");
    curdir(0x7147, 0);
    named("chdir", 0x713B, "C:\\LFNPROBE.TMP\\");
    curdir(0x7147, 0);
    named("chdir", 0x713B, "Missing dir name");
    named("chdir", 0x713B, FILE1);
    named("chdir", 0x713B, "");
    named("rmdir", 0x713A, DIR);
    named("chdir", 0x713B, "C:\\");
    curdir(0x7147, 0);
}

static void group_path(void)
{
    static const WORD hows[] = { 0, 1, 2, 0x8000, 0x8001, 0x8002, 3 };
    int i;
    for (i = 0; i < 7; i++)
        path("c:\\lfnprobe.tmp\\long directory name\\first LONG file.text", hows[i]);
    for (i = 0; i < 3; i++) {
        path("c:/lfnprobe.tmp/longdi~1/../longdi~1/firstl~1.tex", hows[i]);
        path(LONGD, hows[i]);
        path(LONGD "\\", hows[i]);
        path(LONGD "\\Missing file name", hows[i]);
        path(DIR "\\Missing dir\\Missing file", hows[i]);
        path("C:\\", hows[i]);
        path("Q:\\Some name", hows[i]);
        path(LONGD "\\First*", hows[i]);
        path("NUL", hows[i]);
    }
}

static void group_rename(void)
{
    rename_(LONGD "\\Mixed.Txt", LONGD "\\Renamed long name");
    rename_(LONGD "\\Mixed.Txt", LONGD "\\Renamed long name");
    rename_(LONGD "\\Renamed long name", LONGD "\\UPPER.TXT");
    rename_(LONGD "\\Renamed long name", LONGD "\\RENAMED Long Name");
    search(LONGD "\\renamed*", 0x00);
    rename_(LONGD "\\Renamed long name", LONGD "\\Renamed long name");
    rename_(LONGD "\\Renamed long name", DIR "\\Moved long name");
    rename_(DIR "\\Moved long name", DIR "\\Missing dir\\Moved long name");
    rename_(DIR "\\Missing dir\\x", DIR "\\Moved long name");
    rename_(DIR "\\Moved long name", "Q:\\Moved long name");
    rename_(DIR "\\Moved long name", DIR "\\Moved?long name");
    rename_(DIR "\\Moved*", DIR "\\Other name");
    rename_(LONGD "\\Second level", LONGD "\\Another level name");
    rename_(LONGD "\\Another level name", LONGD "\\Second level\\");
    rename_(DIR "\\Moved long name", LONGD "\\Mixed.Txt");
    search(LONGD "\\mixed*", 0x00);
    rename_(LONGD "\\Mixed.Txt", LONGD "\\MIXED.TXT");
    search(LONGD "\\mixed*", 0x00);
    rename_(LONGD "\\Mixed.Txt", LONGD "\\mixed.TXT");
    search(LONGD "\\mixed*", 0x00);
    rename_(LONGD "\\UPPER.TXT", LONGD "\\Upper.Txt");
    search(LONGD "\\upper*", 0x00);
    rename_(LONGD "\\Upper.Txt", LONGD "\\Upper.Txt");
    search(LONGD "\\upper*", 0x00);
    rename_(LONGD "\\Upper.Txt", LONGD "\\UPPER.TXT");
    search(LONGD "\\upper*", 0x00);
}

/* characters above 7Fh: which code page the names are in */
static void group_oem(void)
{
    static char a[60], b[60], c[60];
    static OFSTRUCT of;
    WORD h;
    wsprintf(a, DIR "\\OEM caf%s name", (LPSTR)low);
    h = plain_file(a);
    wsprintf(line, "LFN oem create caf{e}: %s", (LPSTR)(h ? "ok" : res()));
    note();
    h = find1(DIR "\\OEM*", 0, 1);
    codes(fd.name, a, 0);
    codes(fd.alt, b, 0);
    wsprintf(line, "LFN oem find: %s <%s|%s> %x", (LPSTR)res(), (LPSTR)a, (LPSTR)b, r.cx);
    note();
    if (h)
        find_end(h);
    zero();
    regs();
    r.cx = 0;
    wsprintf(a, DIR "\\CAF%s.X", (LPSTR)low);
    dx_(0x3C00, a);
    wsprintf(line, "LFN oem AH=3Ch CAF{e}.X: %s", (LPSTR)res());
    note();
    if (!r.cf) {
        r.bx = r.ax;
        r.ax = 0x3E00;
        i21();
    }
    h = find1(DIR "\\CAF*", 0, 1);
    codes(fd.name, a, 0);
    codes(fd.alt, b, 0);
    wsprintf(line, "LFN oem find: %s <%s|%s>", (LPSTR)res(), (LPSTR)a, (LPSTR)b);
    note();
    if (h)
        find_end(h);
    wsprintf(a, DIR "\\CAF%s.X", (LPSTR)alow);
    h = OpenFile(a, &of, OF_EXIST);
    codes(of.szPathName, c, 0);
    wsprintf(line, "LFN oem OpenFile CAF{e}.X (ANSI): %s [%s]", (LPSTR)(h == HFILE_ERROR ? "not found" : "found"), (LPSTR)c);
    note();
    h = OpenFile(DIR "\\OEMCAF~1", &of, OF_EXIST);
    codes(of.szPathName, c, 0);
    wsprintf(line, "LFN oem OpenFile OEMCAF~1: %s [%s]", (LPSTR)(h == HFILE_ERROR ? "not found" : "found"), (LPSTR)c);
    note();
    path(DIR "\\OEMCAF~1", 1);
    wsprintf(a, DIR "\\OEM caf%s name", (LPSTR)alow);
    h = OpenFile(a, &of, OF_EXIST);
    codes(of.szPathName, c, 0);
    wsprintf(line, "LFN oem OpenFile of the long name (ANSI): %s [%s]", (LPSTR)(h == HFILE_ERROR ? "not found" : "found"), (LPSTR)c);
    note();
    h = OpenFile("c:/lfnprobe.tmp/long directory name/first long file.text", &of, OF_EXIST);
    wsprintf(line, "LFN OpenFile of a long name: %s [%s]", (LPSTR)(h == HFILE_ERROR ? "not found" : "found"), (LPSTR)of.szPathName);
    note();
    h = OpenFile("c:/lfnprobe.tmp/New long name", &of, OF_CREATE);
    wsprintf(line, "LFN OpenFile creates a long name: %s [%s]", (LPSTR)(h == HFILE_ERROR ? "failed" : "ok"), (LPSTR)of.szPathName);
    note();
    if (h != HFILE_ERROR)
        _lclose(h);
    search(DIR "\\New*", 0);
    h = OpenFile("", &of, OF_REOPEN | OF_DELETE);
    wsprintf(line, "LFN OpenFile deletes it: %s", (LPSTR)(h == HFILE_ERROR ? "failed" : "ok"));
    note();
    erase(DIR "\\New*", 1, 0);
    h = _lopen(FILE1, 0);
    wsprintf(line, "LFN _lopen of a long name: %s", (LPSTR)(h == HFILE_ERROR ? "failed" : "ok"));
    note();
    if (h != HFILE_ERROR)
        _lclose(h);
    h = _lcreat(DIR "\\Lcreat long name", 0);
    wsprintf(line, "LFN _lcreat of a long name: %s", (LPSTR)(h == HFILE_ERROR ? "failed" : "ok"));
    note();
    if (h != HFILE_ERROR)
        _lclose(h);
    search(DIR "\\*lcrea*", 0);
    erase(DIR "\\*lcrea*", 1, 0);
    erase(DIR "\\OEM*", 1, 0);
    erase(DIR "\\CAF*", 1, 0);
}

static void group_convert(void)
{
    static DWORD ft[2];
    static char name[20];
    static const char *const names[] = { "First long file.text", "short.txt", "a.b.c.d", ".profile", "a+b=[c].d,e",
                                         "no extension here", "UPPER.TXT", "trailing. ", "x" };
    int i;
    memcpy(ft, &base, sizeof ft);
    zero();
    regs();
    r.ax = 0x71A7;
    r.bx = 0;
    r.ds = SELECTOROF(ft);
    r.si = OFFSETOF(ft);
    i21();
    wsprintf(line, "LFN convert back to DOS: %s %x %x %x", (LPSTR)res(), r.cx, r.dx, r.bx);
    note();
    ft[0] += 1234567L;                  /* 123 ms and a bit */
    zero();
    regs();
    r.ax = 0x71A7;
    r.ds = SELECTOROF(ft);
    r.si = OFFSETOF(ft);
    i21();
    wsprintf(line, "LFN convert to DOS: %s %x %x %x", (LPSTR)res(), r.cx, r.dx, r.bx);
    note();
    zero();
    regs();
    r.ax = 0x71A7;
    r.bx = 2;
    r.ds = r.es = SELECTOROF(ft);
    r.si = r.di = OFFSETOF(ft);
    i21();
    wsprintf(line, "LFN convert BL=2: %s", (LPSTR)res());
    note();
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        alias(names[i], 0x0000);
        alias(names[i], 0x0111);
    }
    alias(names[0], 0x0011);
    alias(names[0], 0x0100);
    wsprintf(name, "Caf%s name", (LPSTR)low);
    alias(name, 0x0111);
    wsprintf(name, "Caf%s name", (LPSTR)alow);
    alias(name, 0x0110);
    alias(name, 0x0100);
}

static void other(WORD ax, WORD b)
{
    _fmemset(buf, 0, sizeof buf);
    zero();
    regs();
    r.ax = ax;
    r.bx = b;
    r.ds = r.es = SELECTOROF(buf);
    r.dx = r.si = r.di = OFFSETOF(buf);
    i21();
    wsprintf(line, "LFN other %x BX=%x: %s [%s]", ax, b, (LPSTR)res(), (LPSTR)buf);
    note();
}

/* 71AAh: a SUBST drive T:, and a current directory on another drive */
static void subst(WORD fn, LPCSTR p, WORD drive)
{
    _fmemset(buf, 0, sizeof buf);
    lstrcpy(buf, p);
    zero();
    regs();
    r.bx = fn << 8 | drive;
    dx_(0x71AA, buf);
    wsprintf(line, "LFN subst %u %u [%s]: %s [%s]", fn, drive, (LPSTR)p, (LPSTR)res(), (LPSTR)buf);
    note();
}

static void group_subst(void)
{
    subst(0, "C:\\Missing dir name", 20);
    subst(0, LONGD, 20);
    subst(0, LONGD, 20);
    subst(0, LONGD, 3);
    subst(2, "", 20);
    subst(2, "", 3);
    subst(2, "", 0);
    subst(3, "", 20);
    path("T:\\first long file.text", 0);
    path("T:\\first long file.text", 1);
    path("T:\\first long file.text", 2);
    path("T:\\first long file.text", 0x8000);
    path("T:\\first long file.text", 0x8001);
    path("T:\\first long file.text", 0x8002);
    path("T:\\", 0);
    path("T:\\", 2);
    volume("T:\\", 32);
    named("chdir", 0x713B, "T:\\Another level name");
    curdir(0x7147, 0);
    curdir(0x7147, 20);
    curdir(0x4700, 20);
    named("chdir", 0x3B00, "T:\\");
    curdir(0x7147, 0);
    curdir(0x7147, 20);
    subst(1, "", 20);
    subst(1, "", 20);
    subst(1, "", 3);
}

static void group_other(void)
{
    zero();
    regs();
    r.ax = 0x710D;
    r.dx = 3;
    i21();
    wsprintf(line, "LFN reset drive: %s", (LPSTR)res());
    note();
    other(0x7100, 0);
    other(0x7142, 0);
    other(0x716D, 0);
    other(0x71A2, 0);
    other(0x71A3, 0);
    other(0x71A4, 0);
    other(0x71A5, 0);
    other(0x71AA, 0x0203);
    other(0x71AA, 0x0213);
    other(0x71AB, 0);
    other(0x71FF, 0);
    /* AH=59h after a failure */
    zero();
    regs();
    dx_(0x7143, DIR "\\Missing file name");
    r.ax = 0x5900;
    r.bx = 0;
    i21();
    wsprintf(line, "LFN AH=59h after a missing file: %x", r.ax);
    note();
}

static void group_erase(void)
{
    WORD h;
    erase(LONGD "\\Missing file name", 0, 0);
    erase(DIR "\\Missing dir\\x", 0, 0);
    erase(LONGD "\\First*", 0, 0);
    erase(LONGD "\\Read only file", 0, 0);
    erase(LONGD "\\Hidden name.x", 0, 0);
    plain_file(LONGD "\\Hidden name.x");
    attr(LONGD "\\Hidden name.x", 1, 2, 0, 0);
    erase(LONGD "\\Hid*", 1, 0);
    erase(LONGD "\\Hid*", 1, 0x0002);
    erase(LONGD "\\Second level", 0, 0x10);
    erase(LONGD "\\Second*", 1, 0x10);
    h = opened(0x716C, LONGD "\\Open file name", 0x42, 0, 0x12, 1);
    erase(LONGD "\\Open file name", 0, 0);
    erase(LONGD "\\Open*", 1, 0);
    r.ax = 0x3E00;
    r.bx = h;
    i21();
    erase(LONGD "\\Open file name", 0, 0);
    erase(LONGD "\\*.txt", 1, 0x2020);
    search(LONGD "\\*.txt", 0x00);
    erase(LONGD "\\Nothing*", 1, 0);
    named("rmdir", 0x713A, LONGD);
    named("rmdir", 0x713A, FILE1);
    named("rmdir", 0x713A, LONGD "\\Missing dir name");
    named("rmdir", 0x713A, DIR "\\Missing dir\\x");
    named("rmdir", 0x713A, LONGD "\\Second level\\");
    named("rmdir", 0x713A, DIR "\\Trailing dots");
    named("rmdir", 0x713A, LONGD "\\Sec*");
    erase(LONGD "\\*.*", 1, 0);
    search(LONGD "\\*", 0x17);
    attr(LONGD "\\Read only file", 1, 0, 0, 0);
    erase(LONGD "\\*", 1, 0x07);
    named("rmdir", 0x713A, LONGD);
    named("rmdir", 0x713A, DIR);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)inst; (void)prev; (void)show;
    check = _fstrstr(cmd, "/C") != NULL;
    if (GetKBCodePage() == 866) {
        low[0] = '\xA2';
        up[0] = '\x82';
    }
    OemToAnsi(low, alow);
    OemToAnsi(up, aup);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    log_file = _lcreat("C:\\LFNPROBE.LOG", 0);
    zero();
    regs();
    r.ax = 0x0E00;                  /* the current drive: C: */
    r.dx = 2;
    i21();
    known_time();
    group_volume();
    group_make();
    group_attr();
    group_find();
    group_curdir();
    group_path();
    group_rename();
    group_oem();
    group_convert();
    group_subst();
    group_other();
    group_erase();
    if (check) {
        wsprintf(line, "LFNPROBE: %d known differences", known);
        put(line);
        put(bad || !lines ? "LFNPROBE: FAIL" : "LFNPROBE: PASS");
    }
    put("LFNPROBE: done");
    if (log_file != HFILE_ERROR)
        _lclose(log_file);
    return check && (bad || !lines);
}
