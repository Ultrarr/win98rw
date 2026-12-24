/* APIPROBD.COM - the DOS side of APIPROBE's group subst: a SUBST drive as
 * DOS programs see it, and made, asked for and removed by one (INT 21h
 * AX=71AAh). The tail is what to do and the drive's letter:
 *   Q everything about the drive   C its entry and the query alone
 *   M make it, for C:\APISUB\SUB   K take it away   O odd arguments
 * and for the group locks, without a letter (INT 21h AH=5Ch):
 *   L locks of C:\APILOCK.TMP       N the same with the program's INT 24h
 * The lines go to C:\APIPROBD.OUT. One with a * depends on the machine.
 * One 16-bit .COM segment, built with gcc -m16 (386 code).
 * SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

/* INT 21h with the registers of rg (ES = DS), and what it returns */
struct { u16 ax, bx, cx, dx, si, di, fl, es; } rg;   /* not static: the call below changes it */
void call21(void);

__asm__(".pushsection .start,\"ax\"\n"
        ".globl _start\n_start:\n\tcld\n\tcalll\tcmain\n\tmovw\t$0x4C00, %ax\n\tint\t$0x21\n"
        ".globl call21\ncall21:\tpushal\n\tpushw\t%es\n\tpushw\t%ds\n\tpopw\t%es\n"
        "\tmovw\trg, %ax\n\tmovw\trg+2, %bx\n\tmovw\trg+4, %cx\n\tmovw\trg+6, %dx\n\tmovw\trg+8, %si\n\tmovw\trg+10, %di\n"
        "\tstc\n\tint\t$0x21\n\tpushw\t%cs\n\tpopw\t%ds\n\tcld\n"
        "\tmovw\t%ax, rg\n\tmovw\t%bx, rg+2\n\tmovw\t%cx, rg+4\n\tmovw\t%dx, rg+6\n\tmovw\t%es, rg+14\n"
        "\tpushfw\n\tpopw\t%ax\n\tmovw\t%ax, rg+12\n\tpopw\t%es\n\tpopal\n\tretl\n.popsection\n");

#define CF (rg.fl & 1)
#define OFF(p) ((u16)(u32)(p))

static char out[7000];
static u16 used;
static u8 drv;                      /* 1 = A: */

static void ch(char c) { if (used < sizeof out) out[used++] = c; }
static void str(const char *s) { while (*s) ch(*s++); }
static void end(void);
static void hex(u32 v, int n) { while (n--) ch("0123456789ABCDEF"[v >> n * 4 & 15]); }
static void val(const char *what, u32 v, int n) { str(what); hex(v, n); }

static u8 peek(u16 seg, u16 off)
{
    u8 v;
    __asm__ volatile("pushw %%fs\n\tmovw %1, %%fs\n\tmovb %%fs:(%%bx), %0\n\tpopw %%fs" : "=q"(v) : "r"(seg), "b"(off));
    return v;
}
static u16 peekw(u16 seg, u16 off) { return (u16)(peek(seg, off) | peek(seg, (u16)(off + 1)) << 8); }

static void dos(u16 ax, u16 bx, u16 cx, u16 dx)
{
    rg.ax = ax; rg.bx = bx; rg.cx = cx; rg.dx = dx;
    call21();
}

/* A line is done. All that is there goes to the file each time: what a
 * program that stops half way was at is seen. */
static void end(void)
{
    str("\r\n");
    u16 ax = rg.ax, fl = rg.fl;
    dos(0x3C00, 0, 0, OFF("C:\\APIPROBD.OUT"));
    u16 h = rg.ax;
    if (!CF) {
        dos(0x4000, h, used, OFF(out));
        dos(0x3E00, h, 0, 0);
    }
    rg.ax = ax;
    rg.fl = fl;
}

static char name[80], buf[300];

/* "X:" + n */
static u16 path(const char *n)
{
    char *o = name;
    *o++ = (char)('A' + drv - 1);
    *o++ = ':';
    while ((*o++ = *n++))
        ;
    return OFF(name);
}

static void result(const char *what)
{
    str(what);
    if (CF)
        val(": error ", rg.ax, 4);
    else
        str(": ok");
}

/* 71AAh, BH what to do: 0 make, 1 remove, 2 ask */
static void ask(u8 d)
{
    buf[0] = 0;
    dos(0x71AA, (u16)(0x200 | d), 0, OFF(buf));
    result("query");
    str(" [");
    str(buf);
    str("]");
    end();
}

static void entry(void)
{
    dos(0x5200, 0, 0, 0);
    u16 ls = rg.es, lo = rg.bx, off = peekw(ls, (u16)(lo + 0x16)), seg = peekw(ls, (u16)(lo + 0x18));
    val("* lastdrive ", peek(ls, (u16)(lo + 0x21)), 2);
    end();
    if (drv > peek(ls, (u16)(lo + 0x21))) {
        str("entry: past the last drive");
        end();
        return;
    }
    off = (u16)(off + (drv - 1) * 0x58);
    val("entry: flags ", peekw(seg, (u16)(off + 0x43)), 4);
    val(" root ", peekw(seg, (u16)(off + 0x4F)), 4);
    str(" [");
    for (u16 i = 0; i < 67 && peek(seg, (u16)(off + i)); i++)
        ch((char)peek(seg, (u16)(off + i)));
    str("]");
    end();
}

static void full(const char *how, u16 ax, u16 cx, const char *n)
{
    buf[0] = 0;
    path(n);
    rg.si = OFF(name);
    rg.di = OFF(buf);
    dos(ax, 0, cx, 0);
    result(how);
    str(" ");
    str(name);
    str(" [");
    if (!CF)
        str(buf);
    str("]");
    end();
}

static void all(void)
{
    u16 h;
    dos(0x4408, drv, 0, 0);
    result("removable");
    if (!CF)
        val(" ", rg.ax, 4);
    end();
    dos(0x4409, drv, 0, 0);
    result("remote");
    if (!CF)
        val(" ", rg.dx, 4);
    end();
    dos(0x440E, drv, 0, 0);
    result("letter");
    if (!CF)
        val(" ", rg.ax & 0xFF, 2);
    end();
    dos(0x3600, 0, 0, 3);
    u16 bx = rg.bx, cx = rg.cx, ax = rg.ax;
    dos(0x3600, 0, 0, drv);
    str(rg.ax == ax && rg.bx == bx && rg.cx == cx ? "space as C:" : "space not as C:");
    end();
    full("truename", 0x6000, 0, "\\X.TXT");
    full("truename", 0x6000, 0, "sub\\q");
    full("truename", 0x6000, 0, "\\");
    full("truename", 0x6000, 0, "\\..\\..\\z");
    static const u16 cl[] = { 0, 1, 2, 0x8000, 0x8001, 0x8002 };
    for (int i = 0; i < 6; i++) {
        val("cx ", cl[i], 4);
        full(" full", 0x7160, cl[i], "\\SUB\\In the directory.text");
    }
    full("full root", 0x7160, 0, "\\");
    full("full root expanded", 0x7160, 0x8000, "\\");
    dos(0x3C00, 0, 0, path("\\D.TXT"));
    h = rg.ax;
    result("create");
    if (!CF)
        dos(0x3E00, h, 0, 0);
    end();
    dos(0x4300, 0, 0, path("\\D.TXT"));
    result("attributes");
    if (!CF)
        val(" ", rg.cx, 4);
    end();
    dos(0x4300, 0, 0, path("\\"));
    result("attributes of the root");
    if (!CF)
        val(" ", rg.cx, 4);
    end();
    dos(0x1A00, 0, 0, OFF(buf));
    str("find:");
    dos(0x4E00, 0, 0x16, path("\\*.*"));
    while (!CF) {
        str(" ");
        str(buf + 30);
        dos(0x4F00, 0, 0, 0);
    }
    end();
    dos(0x4E00, 0, 8, path("\\*.*"));
    result("find label");
    end();
    /* the current drive and directory */
    dos(0x1900, 0, 0, 0);
    u16 was = rg.ax & 0xFF;
    dos(0x0E00, 0, 0, (u16)(drv - 1));
    dos(0x1900, 0, 0, 0);
    val("current drive ", rg.ax & 0xFF, 2);
    end();
    dos(0x3B00, 0, 0, path("\\SUB"));
    result("cd");
    rg.si = OFF(buf);
    buf[0] = 0;
    dos(0x4700, 0, 0, 0);
    str(" [");
    str(buf);
    str("]");
    end();
    entry();
    dos(0x3B00, 0, 0, OFF(".."));
    result("cd up");
    dos(0x3B00, 0, 0, OFF(".."));
    result(" and more");
    rg.si = OFF(buf);
    buf[0] = 0;
    dos(0x4700, 0, 0, 0);
    str(" [");
    str(buf);
    str("]");
    end();
    dos(0x3B00, 0, 0, path("\\"));
    dos(0x0E00, 0, 0, was);
    /* SUBST through the old way of asking: rename across */
    dos(0x4100, 0, 0, path("\\D.TXT"));
    result("delete");
    end();
}

static void make(const char *what, u8 d, const char *to)
{
    dos(0x71AA, d, 0, OFF(to));
    result(what);
    end();
}

static void odd(void)
{
    make("make missing", drv, "C:\\NOSUCH");
    ask(drv);
    make("make", drv, "C:\\APISUB");
    make("make again", drv, "C:\\APISUB\\SUB");
    ask(drv);
    make("make lower case", drv, "c:\\apisub\\");
    ask(drv);
    dos(0x71AA, (u16)(0x100 | drv), 0, 0);
    result("remove");
    end();
    ask(drv);
    dos(0x71AA, (u16)(0x100 | drv), 0, 0);
    result("remove again");
    end();
    make("make relative", drv, "APISUB");
    ask(drv);
    dos(0x71AA, (u16)(0x100 | drv), 0, 0);
    dos(0x3B00, 0, 0, OFF("C:\\APISUB\\SUB"));      /* for "C:" */
    static const char *const to[] = {
        "C:\\APISUB\\", "c:\\apisub", "C:", "C:\\", "\\APISUB", "C:/APISUB", "C:\\APISUB\\SUB\\..", "C:\\APISUB\\X.TXT", "C:\\APISUB\\ALONGD~1",
        "X:\\", "", "C:WINDOWS",
    };
    for (int i = 0; i < 12; i++) {
        str(to[i]);
        make(" made", drv, to[i]);
        ask(drv);
        dos(0x71AA, (u16)(0x100 | drv), 0, 0);
    }
    dos(0x3B00, 0, 0, OFF("C:\\"));
    make("make first", drv, "C:\\APISUB");
    make("make second", (u8)(drv + 1), "Q:\\SUB");
    ask((u8)(drv + 1));
    dos(0x71AA, (u16)(0x100 | (drv + 1)), 0, 0);
    /* rename over the two names of the disk, and back */
    dos(0x3C00, 0, 0, path("\\R.TXT"));
    dos(0x3E00, rg.ax, 0, 0);
    rg.di = OFF("C:\\APISUB\\S.TXT");
    dos(0x5600, 0, 0, path("\\R.TXT"));
    result("rename to C:");
    end();
    dos(0x4100, 0, 0, OFF("C:\\APISUB\\S.TXT"));
    dos(0x4100, 0, 0, path("\\R.TXT"));
    dos(0x6900, drv, 0, OFF(buf));
    result("serial");
    end();
    dos(0x3200, 0, 0, drv);
    val("parameter block ", rg.ax & 0xFF, 2);
    end();
    dos(0x3A00, 0, 0, path("\\"));
    result("remove the root");
    end();
    dos(0x71AA, (u16)(0x100 | drv), 0, 0);
    make("make long", drv, "C:\\APISUB\\A long directory");
    ask(drv);
    entry();
    dos(0x71AA, (u16)(0x100 | drv), 0, 0);
    make("make C", 3, "C:\\APISUB");
    ask(3);
    ask(0);
    make("make 27", 27, "C:\\APISUB");
    ask(27);
    dos(0x71AA, 0x103, 0, 0);
    result("remove C");
    end();
    dos(0x71AA, (u16)(0x300 | drv), 0, OFF(buf));
    result("function 3");
    end();
}

/* ------------------------------------------------- locked byte ranges */
static u16 lh[3];

/* INT 24h: counts, and answers "fail" */
__asm__(".pushsection .text\n.globl crit\ncrit:\tincw\t%cs:crits\n\tmovw\t%di, %cs:critdi\n\tmovb\t$3, %al\n\tiretw\n.popsection\n");
void crit(void);
u16 crits, critdi;

static void lresult(const char *what)
{
    result(what);
    if (!CF)
        val(" ", rg.ax, 4);
    if (crits) {
        val(" INT 24h ", crits, 2);
        val(" DI ", critdi & 0xFF, 2);
        crits = 0;
    }
    u16 fl = rg.fl;
    if (fl & 1) {
        dos(0x5900, 0, 0, 0);
        val(" extended ", rg.ax, 4);
        val(" ", rg.bx, 4);
        val(" ", rg.cx >> 8, 2);
    }
    end();
}
static void lk(const char *what, u8 un, u16 h, u16 at, u16 n)
{
    rg.si = 0;
    rg.di = n;
    dos((u16)(0x5C00 | un), h, 0, at);
    lresult(what);
}
static void lio(const char *what, u8 fn, u16 h, u16 at, u16 n)
{
    dos(0x4200, h, 0, at);
    dos((u16)(fn << 8), h, n, OFF(buf));
    lresult(what);
    dos(0x4201, h, 0, 0);
    val(" position ", rg.ax, 4);
    end();
}
static void dlocks(int own24)
{
    if (own24) {
        __asm__ volatile("movw %0, %%dx\n\tmovw $0x2524, %%ax\n\tint $0x21" : : "g"(OFF(crit)) : "ax", "dx");
    }
    static char name[] = "C:\\APILOCK.TMP";
    name[0] = (char)('A' - 1 + drv);
    for (int i = 0; i < 2; i++) {
        dos(0x3D42, 0, 0, OFF(name));
        lh[i] = rg.ax;
        result("open");
        end();
    }
    lio("read what Windows locked", 0x3F, lh[0], 100, 10);
    lio("read across it", 0x3F, lh[0], 90, 20);
    lio("write there", 0x40, lh[0], 100, 10);
    lk("lock there", 0, lh[0], 120, 1);
    lk("unlock there", 1, lh[0], 100, 50);
    lk("lock", 0, lh[0], 400, 10);
    lk("lock again", 0, lh[0], 400, 10);
    lk("lock, other handle", 0, lh[1], 409, 10);
    lk("lock nothing", 0, lh[1], 600, 0);
    lk("lock with AL 2", 2, lh[0], 700, 1);
    lk("lock, bad handle", 0, 77, 700, 1);
    lk("unlock, other handle", 1, lh[1], 400, 10);
    lk("unlock less", 1, lh[0], 400, 5);
    lio("read", 0x3F, lh[0], 400, 10);
    lio("read, other handle", 0x3F, lh[1], 400, 10);
    lio("write, other handle", 0x40, lh[1], 400, 10);
    lio("cut, other handle", 0x40, lh[1], 300, 0);
    dos(0x4500, lh[0], 0, 0);
    lh[2] = rg.ax;
    lio("read, duplicate", 0x3F, lh[2], 400, 10);
    /* Windows looks at it now: GO goes, and comes back */
    dos(0x4100, 0, 0, OFF("C:\\APILOCK.GO"));
    do {
        __asm__ volatile("movw $0x1680, %%ax\n\tint $0x2F" : : : "ax");
        dos(0x4300, 0, 0, OFF("C:\\APILOCK.GO"));
    } while (CF);
    lio("read what Windows unlocked", 0x3F, lh[0], 100, 10);
    dos(0x3E00, lh[0], 0, 0);
    lio("read, original closed", 0x3F, lh[1], 400, 10);
    dos(0x3E00, lh[2], 0, 0);
    lio("read, both closed", 0x3F, lh[1], 400, 10);
    lk("lock and end", 0, lh[1], 400, 10);
}

void cmain(void);
void __attribute__((used)) cmain(void)
{
    const u8 *t = (const u8 *)0x81;
    __asm__("" : "+r"(t));
    while (*t == ' ')
        t++;
    u8 op = t[0];
    drv = (u8)((t[1] & ~0x20) - 'A' + 1);
    if (op == 'Q' || op == 'C') {
        entry();
        ask(drv);
        if (op == 'Q')
            all();
    } else if (op == 'M') {
        make("make", drv, "C:\\APISUB\\SUB");
        entry();
    } else if (op == 'K') {
        dos(0x71AA, (u16)(0x100 | drv), 0, 0);
        result("remove");
        end();
        entry();
    } else if (op == 'O')
        odd();
    else if (op == 'L' || op == 'N')
        dlocks(op == 'N');
}
