/* TIMEPRBD.EXE (a DOS program) and TIMEPRBW.EXE (a Win16 one) from one
 * source: what INT 21h AH=57h, the times of an open file, answers on
 * Windows 98 and win98rw (docs/cleanroom/lfn.md, "The times of an open
 * file"). Every line is
 *   TIME <case>: <results>
 * and goes to C:\TIMEPROB.LOG and to port E9h, the emulator's debug
 * console. Results: w, u and m are what AL=0, 4 and 6 say (written, used,
 * made) as date,time and for m the 10 ms units; "entry" is the same from
 * the directory (AX=714Eh). A date of today is "today" without its time,
 * a register an answer leaves alone is not shown.
 *   /C      check the lines against timeref.h (mkref.py), ending
 *           "TIMEPROB: PASS" or "TIMEPROB: FAIL"; the exit code is 0 or 1
 *   /D:x    work on drive x, not C:
 *   /F:name only look at that file, which is not written to (on a CD)
 * Built with Open Watcom (mk/win16.mk).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef __WINDOWS__
#include <windows.h>
#endif
#include <string.h>
#include <stdlib.h>
#include "timeref.h"

typedef unsigned short u16;

static char line[400];
static u16 log_file = 0xFFFF;

/* one INT 21h with these registers */
struct r {
    u16 ax, bx, cx, dx, si, di, ds, es, cf;
};
static struct r r;

static void i21(void)
{
    struct r far *p = &r;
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

#define SEGM(p) ((u16)((unsigned long)(void far *)(p) >> 16))
#define OFFS(p) ((u16)(unsigned long)(void far *)(p))

/* AX, BX, CX and DS:DX = p: AX, or 0xFFFF for an error */
static u16 call(u16 ax, u16 bx, u16 cx, const void *p)
{
    memset(&r, 0, sizeof r);
    r.ax = ax;
    r.bx = bx;
    r.cx = cx;
    r.ds = r.es = SEGM(p);
    r.dx = r.si = OFFS(p);
    i21();
    return r.cf ? 0xFFFF : r.ax;
}

/* ------------------------------------------------------------- lines */

static int check, bad, known, lines;

static void add(const char *s) { strcat(line, s); }

static void hex(u16 v)
{
    static const char d[] = "0123456789abcdef";
    char b[5];
    int i;
    for (i = 3; i >= 0; i--, v >>= 4)
        b[i] = d[v & 15];
    b[4] = 0;
    for (i = 0; i < 3 && b[i] == '0'; i++)
        ;
    add(b + i);
}

static void put(const char *s)
{
    int n = strlen(s), i;
    if (log_file != 0xFFFF) {
        call(0x4000, log_file, n, s);
        call(0x4000, log_file, 2, "\r\n");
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

static void begin(const char *s)
{
    strcpy(line, "TIME ");
    add(s);
    add(":");
}

static void end(void)
{
    put(line);
    if (check) {
        const int n = sizeof refs / sizeof refs[0];
        if (lines < n && !strcmp(refs[lines].se, line))
            ;
        else if (lines < n && refs[lines].ours && !strcmp(refs[lines].ours, line))
            known++;
        else {
            bad++;
            put("TIMEPROB: the line above differs from Windows 98");
        }
    }
    lines++;
}

/* ------------------------------------------------------------- times */

static u16 today;
static char buf[400];

static void date(u16 d, u16 t)
{
    if (d == today) {
        add("today");
        return;
    }
    hex(d);
    add(",");
    hex(t);
}

/* AH=57h with every register set; what changed. DX, CX, SI are given */
static void c57(u16 al, u16 h, u16 cx, u16 dx, u16 si)
{
    memset(&r, 0, sizeof r);
    r.ax = 0x5700 | al;
    r.bx = h;
    r.cx = cx;
    r.dx = dx;
    r.si = si;
    r.di = OFFS(buf);
    r.ds = r.es = SEGM(buf);
    i21();
}

static void err(void)
{
    add(" error ");
    hex(r.ax);
}

static void one(const char *name, u16 al, u16 h)
{
    add(name);
    c57(al, h, 0x1111, 0x2222, 0x3333);
    if (r.cf) {
        err();
        return;
    }
    add("=");
    date(r.dx, r.cx);
    if (r.si != 0x3333 && r.dx != today) {
        add(",");
        hex(r.si);
    }
    if (r.ax != (0x5700 | al)) {
        add(" ax ");
        hex(r.ax);
    }
    if (r.bx != h || r.di != OFFS(buf))
        add(" bx or di changed");
}

static void get(u16 h)
{
    one(" w", 0, h);
    one(" u", 4, h);
    one(" m", 6, h);
}

/* the directory entry of the file: AX=714Eh, DOS times */
static void entry(const char *name)
{
    static unsigned char far fd[320];
    u16 far *w = (u16 far *)(fd + 4), h;
    memset(&r, 0, sizeof r);
    r.ax = 0x714E;
    r.cx = 0x27;
    r.si = 1;
    r.ds = SEGM(name);
    r.dx = OFFS(name);
    r.es = SEGM(fd);
    r.di = OFFS(fd);
    i21();
    add(" entry");
    if (r.cf) {
        err();
        return;
    }
    h = r.ax;
    add(" w=");
    date(w[9], w[8]);
    add(" u=");
    date(w[5], w[4]);
    add(" m=");
    date(w[1], w[0]);
    call(0x71A1, h, 0, buf);
}

/* set one; error or ok */
static void set(const char *what, u16 al, u16 h, u16 cx, u16 dx, u16 si)
{
    add(what);
    c57(al, h, cx, dx, si);
    if (r.cf)
        err();
    else {
        add(" ok");
        if (r.ax != (0x5700 | al)) {
            add(" ax ");
            hex(r.ax);
        }
        if (r.bx != h || r.cx != cx || r.dx != dx || r.si != si || r.di != OFFS(buf))
            add(" registers changed");
    }
}

/* ------------------------------------------------------------- files */

static char dir[] = "C:\\TIMEPROB.TMP", f1[] = "C:\\TIMEPROB.TMP\\ONE.TXT", f2[] = "C:\\TIMEPROB.TMP\\TWO.TXT";
static char fl[] = "C:\\TIMEPROB.TMP\\Long name.text";

static u16 make(const char *n)
{
    call(0x4301, 0, 0, n);
    return call(0x3C00, 0, 0, n);
}
static u16 open(const char *n, u16 mode) { return call(0x3D00 | mode, 0, 0, n); }
static void close(u16 h) { call(0x3E00, h, 0, buf); }
static void write(u16 h) { call(0x4000, h, 5, "hello"); }

#define D1 0x2A4F       /* 2001-02-15 */
#define D2 0x2850       /* 2000-02-16 */
#define D3 0x2691       /* 1999-04-17 */
#define T1 0x6001       /* 12:00:02 */
#define T2 0x5463       /* 10:35:06 */

/* the same times for the file each case starts with */
static void known_times(u16 h)
{
    c57(1, h, T1, D1, 0);
    c57(5, h, 0, D2, 0);
    c57(7, h, T2, D3, 0x55);
}

static void fresh(const char *n)
{
    u16 h = make(n);
    write(h);
    known_times(h);
    close(h);
}

static void group_functions(void)
{
    u16 h, al;
    fresh(f1);
    h = open(f1, 2);
    begin("other functions");
    for (al = 0; al < 0x100; al++) {
        if (al == 0 || al == 1 || al >= 4 && al <= 7)
            continue;
        memset(buf, 0, sizeof buf);
        c57(al, h, 0, 0, 0);
        if (r.cf && r.ax == 1)
            continue;
        add(" ");
        hex(al);
        if (r.cf)
            err();
        else {
            add(" ok ax ");
            hex(r.ax);
            add(" cx ");
            hex(r.cx);
        }
    }
    end();
    begin("after them");
    get(h);
    close(h);
    entry(f1);
    end();
}

static void group_new(void)
{
    u16 h = make(f1);
    begin("new file");
    get(h);
    entry(f1);
    end();
    begin("set");
    set(" written", 1, h, T1, D1, 0x1234);
    set(" used", 5, h, 0, D2, 0x1234);
    set(" made", 7, h, T2, D3, 0x55);
    end();
    begin("then");
    get(h);
    end();
    close(h);
    begin("closed");
    entry(f1);
    end();
    h = open(f1, 0);
    begin("opened to read");
    get(h);
    end();
    close(h);
    begin("closed again");
    entry(f1);
    end();
    fresh(f1);
    h = open(f1, 2);
    begin("opened to write");
    get(h);
    close(h);
    entry(f1);
    end();
    memset(&r, 0, sizeof r);
    r.ax = 0x716C;
    r.bx = 2;
    r.dx = 0x12;
    r.ds = SEGM(fl);
    r.si = OFFS(fl);
    i21();
    h = r.ax;
    begin("long name");
    known_times(h);
    get(h);
    close(h);
    entry(fl);
    end();
}

static void group_values(void)
{
    static const u16 units[] = { 0, 1, 99, 100, 199, 200, 255, 256, 0x0155, 0xFFFF };
    static const u16 dates[] = { 0, 1, 0x20, 0x21, 0x1A1, 0x1E1, 0x285E, 0x285D, 0x2A5D, 0x2A40, 0xFF9F, 0xFFFF };
    static const u16 times[] = { 0, 1, 0x1D, 0x1E, 0x1F, 0x0760, 0x0780, 0x07E0, 0xB800, 0xBF7D, 0xC000, 0xFFFF };
    static const char *const names[] = { "written", "used", "made" };
    u16 h, i, k;
    h = make(f1);
    for (i = 0; i < sizeof units / sizeof *units; i++) {
        known_times(h);
        begin("units");
        add(" ");
        hex(units[i]);
        set("", 7, h, T1, D1, units[i]);
        one(" m", 6, h);
        end();
    }
    for (k = 0; k < 3; k++) {
        for (i = 0; i < sizeof dates / sizeof *dates; i++) {
            known_times(h);
            begin(names[k]);
            add(" date ");
            hex(dates[i]);
            set("", k ? 3 + 2 * k : 1, h, T1, dates[i], 0);
            get(h);
            end();
        }
        for (i = 0; i < sizeof times / sizeof *times; i++) {
            known_times(h);
            begin(names[k]);
            add(" time ");
            hex(times[i]);
            set("", k ? 3 + 2 * k : 1, h, times[i], D2 + 1, 0);
            get(h);
            end();
        }
    }
    known_times(h);
    begin("made: zero");
    set(" units 7", 7, h, 0, 0, 7);
    one(" m", 6, h);
    set(" units 200", 7, h, 0, 0, 200);
    one(" m", 6, h);
    end();
    known_times(h);
    c57(1, h, 0, 0, 0);
    c57(5, h, 0, 0, 0);
    c57(7, h, 0, 0, 0);
    begin("all zero");
    get(h);
    close(h);
    entry(f1);
    end();
}

static void group_handles(void)
{
    static const u16 hs[] = { 0, 1, 4, 0x63, 0xFF, 0x100, 0x1234, 0xFFFF };
    u16 h, i;
    char nul[] = "NUL";
    for (i = 0; i < sizeof hs / sizeof *hs; i++) {
        begin("handle");
        add(" ");
        hex(hs[i]);
        get(hs[i]);
        set(" set", 1, hs[i], T1, D1, 0);
        set(" set", 5, hs[i], 0, D3, 0);
        set(" set", 7, hs[i], T1, D1, 0);
        one(" u", 4, hs[i]);
        end();
    }
    h = open(nul, 2);
    begin("NUL");
    get(h);
    set(" set", 1, h, T1, D1, 0);
    set(" set", 5, h, 0, D3, 0);
    set(" set", 7, h, T1, D1, 0);
    get(h);
    set(" set", 5, h, 0, 1, 0);
    end();
    close(h);
    begin("closed handle");
    get(h);
    set(" set", 1, h, T1, D1, 0);
    set(" set", 5, h, 0, D1, 0);
    set(" set", 7, h, T1, D1, 0);
    end();
    begin("closed handle, bad function");
    set("", 0x44, h, 0, 0, 0);
    set("", 0x07, h, 0, 0, 0xFFFF);
    set("", 0x05, h, 0, 0, 0);
    end();
    fresh(f1);
    h = open(f1, 0);
    begin("read handle");
    set(" set", 1, h, T2, D3, 0);
    set(" set", 5, h, 0, D3, 0);
    set(" set", 7, h, T1, D1, 1);
    get(h);
    close(h);
    entry(f1);
    end();
    fresh(f1);
    h = open(f1, 1);
    begin("write-only handle");
    get(h);
    set(" set", 7, h, T1, D1, 1);
    one(" m", 6, h);
    close(h);
    entry(f1);
    end();
    fresh(f1);
    call(0x4301, 0, 1, f1);
    h = open(f1, 0);
    begin("read-only file");
    set(" set", 1, h, T2, D3, 0);
    set(" set", 5, h, 0, D3, 0);
    set(" set", 7, h, T1, D1, 1);
    get(h);
    close(h);
    entry(f1);
    end();
    call(0x4301, 0, 0, f1);
}

static void group_order(void)
{
    u16 h, g;
    static const u16 als[] = { 1, 5, 7 };
    int i;
    fresh(f1);
    h = open(f1, 2);
    write(h);
    begin("written to");
    get(h);
    entry(f1);
    end();
    call(0x6800, h, 0, buf);
    begin("committed");
    get(h);
    entry(f1);
    end();
    close(h);
    begin("written to, closed");
    entry(f1);
    end();
    fresh(f1);
    h = open(f1, 2);
    write(h);
    c57(1, h, T2, D3, 0);
    begin("set after a write");
    get(h);
    end();
    close(h);
    begin("set after a write, closed");
    entry(f1);
    end();
    fresh(f1);
    h = open(f1, 2);
    c57(1, h, T2, D3, 0);
    write(h);
    begin("write after set");
    get(h);
    close(h);
    entry(f1);
    end();
    for (i = 0; i < 3; i++) {
        fresh(f1);
        h = open(f1, 2);
        c57(als[i], h, T1, D3 + 1, 7);
        call(0x3F00, h, 5, buf);
        close(h);
        begin("only");
        add(" ");
        hex(als[i]);
        add(" set, read, closed");
        entry(f1);
        end();
    }
    fresh(f1);
    h = open(f1, 2);
    c57(5, h, 0, D3, 0);
    write(h);
    begin("used set, then written to");
    get(h);
    close(h);
    entry(f1);
    end();
    /* two handles: opened twice, and the same one twice (AH=45h) */
    for (i = 0; i < 2; i++) {
        fresh(f1);
        h = open(f1, 0x42);
        g = i ? call(0x4500, h, 0, buf) : open(f1, 0x42);
        c57(1, h, T2, D3, 0);
        c57(5, h, 0, D3, 0);
        c57(7, h, T1, D1, 9);
        begin(i ? "duplicate" : "second handle");
        get(g);
        end();
        close(h);
        begin(i ? "duplicate, first closed" : "second handle, first closed");
        get(g);
        entry(f1);
        end();
        close(g);
        begin(i ? "duplicate, both closed" : "second handle, both closed");
        entry(f1);
        end();
    }
    fresh(f1);
    h = open(f1, 0);
    begin("attributes set while open");
    call(0x4301, 0, 2, f1);
    get(h);
    close(h);
    entry(f1);
    end();
    call(0x4301, 0, 0, f1);
    fresh(f1);
    h = make(f1);
    begin("created again");
    get(h);
    close(h);
    entry(f1);
    end();
    fresh(f1);
    call(0x4100, 0, 0, f2);
    memset(&r, 0, sizeof r);
    r.ax = 0x5600;
    r.ds = SEGM(f1);
    r.dx = OFFS(f1);
    r.es = SEGM(f2);
    r.di = OFFS(f2);
    i21();
    begin("renamed");
    entry(f2);
    end();
}

/* a file that is not ours */
static void look(const char *n)
{
    u16 h = open(n, 0);
    begin("file");
    if (h == 0xFFFF)
        err();
    else {
        get(h);
        set(" set", 1, h, T1, D1, 0);
        set(" set", 5, h, 0, D1, 0);
        set(" set", 7, h, T1, D1, 0);
        get(h);
        close(h);
    }
    entry(n);
    end();
}

static int run(const char far *cmd)
{
    static char args[130];
    char *p;
    int i;
    for (i = 0; cmd[i] && cmd[i] != '\r' && i < 129; i++)
        args[i] = cmd[i];
    check = strstr(args, "/C") != NULL;
    call(0x2A00, 0, 0, buf);
    today = (r.cx - 1980) << 9 | (r.dx >> 8) << 5 | (r.dx & 0xFF);
    log_file = call(0x3C00, 0, 0, "C:\\TIMEPROB.LOG");
    if ((p = strstr(args, "/D:")) != NULL)
        dir[0] = f1[0] = f2[0] = fl[0] = p[3];
    if ((p = strstr(args, "/F:")) != NULL)
        look(p + 3);
    else {
        call(0x3900, 0, 0, dir);
        group_functions();
        group_new();
        group_values();
        group_handles();
        group_order();
        call(0x4100, 0, 0, f1);
        call(0x4100, 0, 0, f2);
        memset(&r, 0, sizeof r);
        r.ax = 0x7141;
        r.ds = SEGM(fl);
        r.dx = OFFS(fl);
        i21();
        call(0x3A00, 0, 0, dir);
    }
    if (check) {
        if (lines != sizeof refs / sizeof refs[0])
            bad++;
        strcpy(line, "TIMEPROB: known differences: ");
        hex(known);
        put(line);
        put(bad ? "TIMEPROB: FAIL" : "TIMEPROB: PASS");
    }
    put("TIMEPROB: done");
    close(log_file);
    return check && bad;
}

#ifdef __WINDOWS__
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)inst; (void)prev; (void)show;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    return run(cmd);
}
#else
int main(int argc, char **argv)
{
    static char all[130];
    int i;
    for (i = 1; i < argc; i++) {
        strcat(all, argv[i]);
        strcat(all, " ");
    }
    i = strlen(all);
    if (i)
        all[i - 1] = 0;
    return run(all);
}
#endif
