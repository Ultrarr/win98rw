/* WININIT.EXE - replaces and deletes files that were in use, before
 * win98rw starts: the [rename] section of WININIT.INI, which setup
 * programs write before they ask for a restart (docs/cleanroom/wininit.md).
 *
 * FDCONFIG.SYS runs it (INSTALL=) before W98RW.COM, so that nothing on the
 * disk is in use, not even the kernel. Without a WININIT.INI next to it, it
 * ends at once and says nothing. Afterwards the file is WININIT.BAK.
 *
 * Usage: WININIT
 * Built with Open Watcom for DOS (small model; stdio.h only for rename).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <bios.h>
#include <direct.h>
#include <dos.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <string.h>

#define MAXLINE 512
#define MAXPATH 260
#define WAIT_TICKS 182          /* how long a message waits for a key: 10 s */
#define ANY (_A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_SUBDIR)

static int failed;

static void say(const char *s)
{
    unsigned n;
    _dos_write(1, s, strlen(s), &n);
}

static void problem(const char *what, const char *a, const char *b)
{
    failed = 1;
    say("WININIT: ");
    say(what);
    say(a);
    if (b) {
        say("\r\n    with ");
        say(b);
    }
    say("\r\n");
}

/* ---------------------------------------------------------------- files */

/* the attributes of a file or directory, -1 if there is none */
static int attr_of(const char *path)
{
    unsigned a;
    return *path && !_dos_getfileattr(path, &a) ? (int)a : -1;
}

static int delete_file(const char *path)
{
    unsigned a;
    if (!_dos_getfileattr(path, &a) && a & (_A_RDONLY | _A_HIDDEN | _A_SYSTEM))
        _dos_setfileattr(path, _A_NORMAL);
    return unlink(path);
}

/* the last component of a path */
static const char *base_of(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

/* DOS cuts a longer name down to 8.3, and that is another file's */
static int is_83(const char *path)
{
    const char *b = base_of(path), *dot = strchr(b, '.');
    if (!strcmp(b, ".") || !strcmp(b, ".."))
        return 1;
    if (!dot)
        return strlen(b) <= 8;
    return dot - b <= 8 && strlen(dot + 1) <= 3 && !strchr(dot + 1, '.');
}

static int drive_of(const char *path)
{
    unsigned d;
    if (path[0] && path[1] == ':')
        return path[0] & 0x1F;
    _dos_getdrive(&d);
    return (int)d;
}

/* everything in the directory path (room for MAXPATH), then itself */
static int delete_tree(char *path)
{
    struct find_t f;
    unsigned n = strlen(path);
    int bad = 0;
    strcpy(path + n, "\\*.*");
    if (n + 16 < MAXPATH && !_dos_findfirst(path, ANY, &f))
        do {
            if (!strcmp(f.name, ".") || !strcmp(f.name, ".."))
                continue;
            strcpy(path + n + 1, f.name);
            if (!(f.attrib & _A_SUBDIR))
                bad |= delete_file(path);
            else if (n + 32 < MAXPATH)
                bad |= delete_tree(path);
            else
                bad = 1;
        } while (!_dos_findnext(&f));
    path[n] = 0;
    _dos_setfileattr(path, _A_NORMAL);
    return rmdir(path) | bad;
}

/* -------------------------------------------------------------- entries */

static void delete_entry(const char *path)
{
    int a = attr_of(path);
    if (a < 0 || a & _A_SUBDIR || !is_83(path))
        return;
    if (delete_file(path))
        problem("cannot delete ", path, 0);
}

static void delete_dir_entry(const char *path)
{
    static char p[MAXPATH];
    int a = attr_of(path);
    const char *b = base_of(path);
    /* never a root, and no "." or "..": those are not names of a directory */
    if (a < 0 || !(a & _A_SUBDIR) || !*b || *b == '.' || strlen(path) > MAXPATH - 32)
        return;
    strcpy(p, path);
    if (delete_tree(p))
        problem("cannot delete all of ", path, 0);
}

static void rename_entry(const char *to, const char *from)
{
    int a = attr_of(from), b;
    if (a < 0 || !is_83(from))      /* done already, or never there */
        return;
    b = attr_of(to);
    if (!stricmp(to, from))
        return;
    /* what cannot work must not cost the old file */
    if (strpbrk(to, "*?") || (b >= 0 && b & _A_SUBDIR) || drive_of(to) != drive_of(from) ||
        (b >= 0 && delete_file(to)) || rename(from, to))
        problem("cannot replace ", to, from);
}

/* one line of the section: "new name=old name", "NUL=file to delete" or
 * "DIRNUL=directory to delete". Blanks, commas and = part the words. */
static void entry(char *l)
{
    char *key = l, *val;
    l += strcspn(l, " =,");
    val = l;
    val += strspn(val, " ,");
    if (l == key || !strchr(val, '=')) {
        problem("cannot understand ", key, 0);
        return;
    }
    if (*val != '=')                /* a name with a blank in it: passed over */
        return;
    *l = 0;
    val++;
    val += strspn(val, " =,");
    val[strcspn(val, " =,")] = 0;
    if (!*val)
        return;
    if (!stricmp(key, "NUL"))
        delete_entry(val);
    else if (!stricmp(key, "DIRNUL"))
        delete_dir_entry(val);
    else
        rename_entry(key, val);
}

/* ------------------------------------------------------- the file itself */

static int fd;
static char buf[1024];
static unsigned have, at;

static int next_char(void)
{
    if (at == have) {
        at = 0;
        if (_dos_read(fd, buf, sizeof buf, &have))
            have = 0;
        if (!have)
            return -1;
    }
    return (unsigned char)buf[at++];
}

/* the next line without its end and the blanks before it; 0 at the end of
 * the file. *cut: it was longer than MAXLINE - 1. */
static int next_line(char *l, int *cut)
{
    unsigned n = 0;
    int c;
    *cut = 0;
    while ((c = next_char()) >= 0 && c != '\n')
        if (n < MAXLINE - 1)
            l[n++] = (char)c;
        else
            *cut = 1;
    if (c < 0 && !n)
        return 0;
    while (n && (l[n - 1] == '\r' || l[n - 1] == ' ' || l[n - 1] == '\t'))
        n--;
    l[n] = 0;
    return 1;
}

static void wait_key(void)
{
    long t0, t;
    say("Some files could not be replaced or deleted. Press a key to go on.\r\n");
    _bios_timeofday(_TIME_GETCLOCK, &t0);
    do {
        if (_bios_keybrd(_KEYBRD_READY)) {
            _bios_keybrd(_KEYBRD_READ);
            break;
        }
        _bios_timeofday(_TIME_GETCLOCK, &t);
    } while (t >= t0 && t - t0 < WAIT_TICKS);
}

int main(int argc, char **argv)
{
    static char ini[MAXPATH], bak[MAXPATH], line[MAXLINE];
    int in = 0, cut;
    char *b;
    (void)argc;
    if (strlen(argv[0]) >= MAXPATH - 12)
        return 0;
    strcpy(ini, argv[0]);
    b = (char *)base_of(ini);
    strcpy(b, "WININIT.INI");
    strcpy(bak, ini);
    strcpy(bak + (b - ini), "WININIT.BAK");
    if (_dos_open(ini, O_RDONLY, &fd))
        return 0;
    say("Replacing files that were in use...\r\n");
    while (next_line(line, &cut)) {
        if (line[0] == '[') {
            if (in)
                break;              /* one section only */
            in = !strnicmp(line, "[rename]", 8);
        } else if (in && line[0] && line[0] != ';' && line[0] != 0x1A) {
            if (cut)
                problem("the line is too long: ", line, 0);
            else
                entry(line);
        }
    }
    _dos_close(fd);
    /* only now, so that a start cut short begins again; what was done is
     * passed over then */
    if (attr_of(ini) >= 0) {
        delete_file(bak);
        if (rename(ini, bak) && delete_file(ini))
            problem("cannot rename ", ini, 0);
    }
    if (failed)
        wait_key();
    return 0;
}
