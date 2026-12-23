/* SUBST.COM - makes a drive letter stand for a directory (kernel/subst.c,
 * docs/cleanroom/subst.md), for the command line and for batch files:
 *   SUBST            what drives there are
 *   SUBST Q: C:\DIR  drive Q: is the directory
 *   SUBST Q: /D      and is it no longer
 * Exit code 0, or 1 when it could not be done. The work is INT 21h
 * AX=71AAh's, so the drives are there for every program until Windows ends.
 * One 16-bit .COM segment, built with gcc -m16 (386 code).
 * SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

/* INT 21h with the registers of rg (ES = DS), and what it returns */
struct { u16 ax, bx, cx, dx, si, di, fl; } rg;      /* not static: the call below changes it */
void call21(void);

__asm__(".pushsection .start,\"ax\"\n"
        ".globl _start\n_start:\n\tcld\n\tcalll\tcmain\n\tmovb\t$0x4C, %ah\n\tint\t$0x21\n"
        ".globl call21\ncall21:\tpushal\n"
        "\tmovw\trg, %ax\n\tmovw\trg+2, %bx\n\tmovw\trg+4, %cx\n\tmovw\trg+6, %dx\n\tmovw\trg+8, %si\n\tmovw\trg+10, %di\n"
        "\tstc\n\tint\t$0x21\n\tcld\n\tmovw\t%ax, rg\n\tpushfw\n\tpopw\t%ax\n\tmovw\t%ax, rg+12\n\tpopal\n\tretl\n.popsection\n");

#define CF (rg.fl & 1)
#define OFF(p) ((u16)(u32)(p))

static void str(const char *s)
{
    while (*s) {
        rg.ax = 0x0200;
        rg.dx = (u8)*s++;
        call21();
    }
}

/* 71AAh, what: 0 make, 1 remove, 2 ask. 0, or DOS's error */
static u16 subst(int what, u8 drive, char *path)
{
    rg.ax = 0x71AA;
    rg.bx = (u16)(what << 8 | drive);
    rg.dx = OFF(path);
    call21();
    return CF ? rg.ax ? rg.ax : 1 : 0;
}

static char arg[130], full[262];

static int fail(const char *why)
{
    str(why);
    str("\r\n");
    return 1;
}

int cmain(void);
int __attribute__((used)) cmain(void)
{
    const u8 *t = (const u8 *)0x81;
    __asm__("" : "+r"(t));
    while (*t == ' ' || *t == '\t')
        t++;
    if (*t == '\r') {
        for (u8 d = 1; d <= 26; d++)
            if (!subst(2, d, full)) {
                char line[] = "Q: => ";
                line[0] = (char)('A' + d - 1);
                str(line);
                str(full);
                str(full[2] ? "\r\n" : "\\\r\n");   /* a root is given as "C:" */
            }
        return 0;
    }
    u8 d = (u8)((t[0] & ~0x20) - 'A' + 1);
    if (d < 1 || d > 26 || t[1] != ':' || (t[2] != ' ' && t[2] != '\t'))
        return fail("SUBST [drive: [directory | /D]]");
    t += 2;
    while (*t == ' ' || *t == '\t')
        t++;
    int n = 0;
    for (; *t != '\r' && n < 128; t++)
        if (*t != '"')
            arg[n++] = (char)*t;
    while (n && (arg[n - 1] == ' ' || arg[n - 1] == '\t'))
        n--;
    arg[n] = 0;
    if (arg[0] == '/' && (arg[1] & ~0x20) == 'D' && !arg[2])
        return subst(1, d, full) ? fail("Not a drive made by SUBST") : 0;
    if (!n)
        return fail("SUBST [drive: [directory | /D]]");
    /* 7160h: the whole path, long names as they are */
    rg.ax = 0x7160;
    rg.cx = 2;
    rg.si = OFF(arg);
    rg.di = OFF(full);
    call21();
    char *path = CF ? arg : full;
    for (n = 0; path[n]; n++)
        ;
    if (n > 3 && path[n - 1] == '\\')
        path[n - 1] = 0;
    switch (subst(0, d, path)) {
    case 0: return 0;
    case 15: return fail("The drive letter is in use");
    }
    return fail("Directory not found");
}
