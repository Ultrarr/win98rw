/* CDSWAPD.COM - what DOS programs see when the disc in the CD-ROM drive is
 * changed, taken out, or has audio tracks: the root, two files, the free
 * space (INT 21h) and MSCDEX's calls and device requests (INT 2Fh
 * AX=15xxh). The DOS side of cdswap.c, with the same "@CD" lines and discs.
 * S data discs changed, O with a file left open, M audio discs; none = all.
 * The log goes to port E9h and the screen.
 * One 16-bit .COM segment, built with gcc -m16 (386 code).
 * SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

/* INT n with the registers of rg (ES = DS), and what it returns */
struct { u16 ax, bx, cx, dx, si, di, fl; } rg;       /* not static: the calls below change it */
void call21(void), call2f(void);

__asm__(".pushsection .start,\"ax\"\n"
        ".globl _start\n_start:\n\tcld\n\tcalll\tcmain\n\tmovw\t$0x4C00, %ax\n\tint\t$0x21\n"
        ".macro CALLINT n\n\tpushal\n\tpushw\t%es\n\tpushw\t%ds\n\tpopw\t%es\n"
        "\tmovw\trg, %ax\n\tmovw\trg+2, %bx\n\tmovw\trg+4, %cx\n\tmovw\trg+6, %dx\n\tmovw\trg+8, %si\n\tmovw\trg+10, %di\n"
        "\tclc\n\tint\t$\\n\n\tcld\n"
        "\tmovw\t%ax, rg\n\tmovw\t%bx, rg+2\n\tmovw\t%cx, rg+4\n\tmovw\t%dx, rg+6\n"
        "\tpushfw\n\tpopw\t%ax\n\tmovw\t%ax, rg+12\n\tpopw\t%es\n\tpopal\n\tretl\n.endm\n"
        ".globl call21, call2f\ncall21:\tCALLINT 0x21\ncall2f:\tCALLINT 0x2f\n.popsection\n");

#define CF (rg.fl & 1)
#define OFF(p) ((u16)(u32)(p))

static void ch(char c)
{
    __asm__ volatile("outb %0, $0xe9" :: "a"(c));
    if (c == '\n') {
        rg.ax = 0x0200;
        rg.dx = '\r';
        call21();
    }
    rg.ax = 0x0200;
    rg.dx = (u8)c;
    call21();
}

static void str(const char *s) { while (*s) ch(*s++); }

static void hex(u32 v, int n)
{
    while (n--)
        ch("0123456789ABCDEF"[v >> n * 4 & 15]);
}

static void val(const char *what, u32 v, int n)
{
    str(what);
    hex(v, n);
}

static void bytes(const u8 *p, int n)
{
    while (n--) {
        ch(' ');
        hex(*p++, 2);
    }
}

static void wait(u32 ticks)
{
    /* the BIOS's tick count, read through a far pointer */
    u32 t0, t;
    __asm__ volatile("pushw %%fs\n\tmovw $0x40, %%ax\n\tmovw %%ax, %%fs\n\tmovl %%fs:0x6c, %0\n\tpopw %%fs" : "=d"(t0) :: "ax");
    do {
        rg.ax = 0x1680;             /* the rest of this time slice to the others */
        call2f();
        __asm__ volatile("pushw %%fs\n\tmovw $0x40, %%ax\n\tmovw %%ax, %%fs\n\tmovl %%fs:0x6c, %0\n\tpopw %%fs" : "=d"(t) :: "ax");
    } while (t - t0 < ticks);
}

static void disc(const char *cmd)
{
    str("@CD ");
    str(cmd);
    str("\n");
    wait(6 * 18);
}

static u8 drv;                      /* 3 = D: */
static u8 buf[4096], req[32], ctl[16];
static char name[24];

static const char *path(const char *n)
{
    char *o = name;
    *o++ = (char)('A' + drv);
    *o++ = ':';
    *o++ = '\\';
    while ((*o++ = *n++))
        ;
    return name;
}

static u16 open_it(const char *n)   /* the handle, 0 if it does not open */
{
    rg.ax = 0x3D00;
    rg.dx = OFF(path(n));
    call21();
    u16 h = rg.ax, bad = CF;
    str("  open ");
    str(n);
    if (bad)
        val(": error ", h, 2);
    else
        str(": ok");
    str("\n");
    return bad ? 0 : h;
}

static void close_it(u16 h)
{
    rg.ax = 0x3E00;
    rg.bx = h;
    call21();
}

/* BIG.BIN: the dword at offset i is i, its top byte 'A' or 'B' (the disc) */
static void read_at(const char *what, u16 h, u32 at)
{
    rg.ax = 0x4200;
    rg.bx = h;
    rg.cx = (u16)(at >> 16);
    rg.dx = (u16)at;
    call21();
    rg.ax = 0x3F00;
    rg.bx = h;
    rg.cx = sizeof buf;
    rg.dx = OFF(buf);
    call21();
    u16 got = rg.ax, bad = CF;
    str("  read ");
    str(what);
    val(" at ", at, 5);
    if (bad)
        val(": error ", got, 2);
    else {
        val(": bytes ", got, 4);
        if (got) {
            int wrong = 0;
            for (u32 i = 0; i < got / 4u; i++)
                wrong += (((u32 *)buf)[i] & 0xFFFFFF) != at + i * 4;
            str(" disc ");
            ch((char)buf[3]);
            val(" wrong ", (u32)wrong, 3);
        }
    }
    str("\n");
}

static u16 request(u8 cmd)
{
    req[0] = 0x1A;
    req[1] = 0;
    req[2] = cmd;
    req[3] = req[4] = 0;
    rg.ax = 0x1510;
    rg.cx = drv;
    rg.bx = OFF(req);
    call2f();
    return (u16)(req[3] | req[4] << 8);
}

static u16 dseg(void)
{
    u16 s;
    __asm__("movw %%ds, %0" : "=r"(s));
    return s;
}

static void ioctl(const char *what, u8 code, u8 arg, int n)
{
    for (unsigned i = 0; i < sizeof ctl; i++)
        ctl[i] = 0;
    for (unsigned i = 0; i < sizeof req; i++)
        req[i] = 0;
    ctl[0] = code;
    ctl[1] = arg;
    *(u16 *)(req + 14) = OFF(ctl);
    *(u16 *)(req + 16) = dseg();
    *(u16 *)(req + 18) = (u16)n;
    val("  ", request(3), 4);
    str(" ");
    str(what);
    bytes(ctl + 1, n - 1);
    str("\n");
}

static void play(const char *what, u8 cmd, u32 at, u32 n)
{
    for (unsigned i = 0; i < sizeof req; i++)
        req[i] = 0;
    *(u32 *)(req + 14) = at;
    *(u32 *)(req + 18) = n;
    val("  ", request(cmd), 4);
    str(" ");
    str(what);
    str("\n");
}

static void look(const char *tag)
{
    static struct { u8 r[21], attr; u16 time, date; u32 size; char name[13]; } __attribute__((packed)) dta;
    str(tag);
    str(":\n");
    rg.ax = 0x1A00;
    rg.dx = OFF(&dta);
    call21();
    for (int label = 1; label >= 0; label--) {
        rg.ax = 0x4E00;
        rg.cx = label ? 0x08 : 0x10;
        rg.dx = OFF(path("*.*"));
        call21();
        while (!CF) {
            str(label ? "  label: " : "  root: ");
            str(dta.name);
            val(" ", dta.size, 6);
            val(" attributes ", dta.attr, 2);
            str("\n");
            if (label)
                break;
            rg.ax = 0x4F00;
            call21();
        }
        if (CF) {
            u16 e = rg.ax;
            str(label ? "  label" : "  root");
            val(": error ", e, 2);
            str("\n");
        }
    }
    rg.ax = 0x3600;
    rg.dx = (u16)(drv + 1);
    call21();
    u16 a = rg.ax, b = rg.bx, c = rg.cx, d = rg.dx;
    val("  space: ", a, 4);
    val(" ", c, 4);
    val(" free ", b, 4);
    val(" total ", d, 4);
    str("\n");
    u16 h = open_it("ID.TXT");
    if (h) {
        rg.ax = 0x3F00;
        rg.bx = h;
        rg.cx = 60;
        rg.dx = OFF(buf);
        call21();
        u16 n = rg.ax;
        if (CF)
            val("  ID.TXT: error ", n, 2);
        else {
            buf[n] = 0;
            for (u16 i = 0; i < n; i++)
                if (buf[i] < ' ')
                    buf[i] = 0;
            str("  ID.TXT: ");
            str((char *)buf);
        }
        str("\n");
        close_it(h);
    }
    rg.ax = 0x150B;
    rg.cx = drv;
    call2f();
    a = rg.ax, b = rg.bx;
    val("  150B: supported ", a != 0, 1);
    val(" ", b, 4);
    rg.ax = 0x1505;
    rg.cx = drv;
    rg.dx = 0;
    rg.bx = OFF(buf);
    buf[1] = buf[40] = 0;
    call2f();
    a = rg.ax, b = CF;
    val("\n  1505: carry ", b, 1);
    val(" ", a, 4);
    str(" ");
    buf[46] = 0;
    if (!b)
        str((char *)buf + 40);
    rg.ax = 0x1508;                 /* sector 16 */
    rg.cx = drv;
    rg.dx = 1;
    rg.si = 0;
    rg.di = 16;
    rg.bx = OFF(buf);
    call2f();
    a = rg.ax, b = CF;
    val("\n  1508: carry ", b, 1);
    if (b)
        val(" ", a, 4);
    str("\n");
    ioctl("media changed:", 9, 0, 2);
    ioctl("media changed:", 9, 0, 2);
    ioctl("device status:", 6, 0, 5);
    ioctl("sector size:", 7, 0, 4);
    ioctl("volume size:", 8, 0, 5);
    ioctl("audio disc:", 10, 0, 7);
    ioctl("track 1:", 11, 1, 7);
    ioctl("track 2:", 11, 2, 7);
    ioctl("track 3:", 11, 3, 7);
    ioctl("track 4:", 11, 4, 7);
    ioctl("audio status:", 15, 0, 11);
}

/* track 2 of the disc: play, pause, resume, stop */
static void audio(void)
{
    ioctl("track 2:", 11, 2, 7);
    u32 at = (u32)(ctl[4] * 60 + ctl[3]) * 75 + ctl[2] - 150;
    play("play 3 s of track 2", 132, at, 225);
    wait(27);
    ioctl("Q channel after 1.5 s:", 12, 0, 6);
    ioctl("audio status:", 15, 0, 11);
    play("stop", 133, 0, 0);
    ioctl("audio status:", 15, 0, 11);
    play("resume", 136, 0, 0);
    play("stop", 133, 0, 0);
    play("stop", 133, 0, 0);
    ioctl("audio status:", 15, 0, 11);
    play("resume", 136, 0, 0);
    play("play 3 s of track 2", 132, at, 225);
    wait(100);
    ioctl("device status after the end:", 6, 0, 5);
    ioctl("audio status:", 15, 0, 11);
}

static u8 on(char c)
{
    extern const u8 tail[];         /* the command tail, 80h in the PSP */
    const u8 *t = tail;
    int any = 0, hit = 0;
    for (int i = 1; i <= t[0]; i++) {
        any |= t[i] > ' ';
        hit |= (t[i] | 32) == c;
    }
    return !any || hit;
}

void cmain(void)
{
    u8 s = on('s'), o = on('o'), m = on('m');
    rg.ax = 0x1500;
    rg.bx = 0;
    call2f();
    if (!rg.bx) {
        str("CDSWAPD: no CD-ROM drive\nCDSWAPD: done\n");
        return;
    }
    drv = (u8)rg.cx;
    /* critical errors fail the call: INT 24h answers 3 */
    static const u8 fail[] = { 0xB0, 3, 0xCF };
    rg.ax = 0x2524;
    rg.dx = OFF(fail);
    call21();
    val("CDSWAPD: drive ", drv, 2);
    str("\n");
    if (s) {
        disc("load A");
        look("DS1 disc A");
        disc("load B");
        look("DS2 disc B, changed at once");
        disc("eject");
        look("DS3 no disc");
        disc("load A");
        look("DS4 disc A after the empty drive");
    }
    if (o) {
        disc("load A");
        str("DO1 a file opened on disc A\n");
        u16 a = open_it("BIG.BIN");
        read_at("A's BIG.BIN", a, 0);
        disc("eject");
        str("DO2 no disc\n");
        read_at("A's BIG.BIN", a, 600000);
        disc("load B");
        str("DO3 disc B, A's file open\n");
        read_at("A's BIG.BIN", a, 700000);
        u16 b = open_it("BIG.BIN");
        read_at("B's BIG.BIN", b, 100000);
        disc("load A");
        str("DO4 disc A, files of both open\n");
        read_at("A's BIG.BIN", a, 800000);
        read_at("B's BIG.BIN", b, 200000);
        close_it(b);
        close_it(a);
        look("DO4 disc A, all closed");
    }
    if (m) {
        disc("load AUDIO");
        look("DM1 audio disc");
        audio();
        disc("load MIXED");
        look("DM2 mixed disc");
        audio();
        disc("load A");
        look("DM3 disc A after the audio discs");
    }
    str("CDSWAPD: done\n");
}
