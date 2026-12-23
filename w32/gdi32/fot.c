/* GDI32.DLL for win98rw: .FOT files, which give a TrueType font to
 * AddFontResource on Windows 3.1 and 9x. CreateScalableFontResource makes
 * one: a 16-bit resource module (NE) with the name of the .TTF file
 * (resource type 00CCh, number 1) and the font's description (FONTDIR).
 * The layout was seen in files that Windows 98 SE made
 * (docs/cleanroom/fot.md).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

#define NE 0x80                     /* the new header, after the DOS program */
#define TABLES 0x40                 /* in it: the resource table */
#define TTF_AT 0x400                /* the resource with the name, 80h bytes */
#define TTF_ROOM 0x80
#define DIR_AT 0x480                /* the FONTDIR resource */
#define INFO (DIR_AT + 4)           /* in it: the FONTINFO structure */
#define FOT_ROOM 0x600

static void w16(u8 *p, unsigned v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void w32(u8 *p, u32 v) { w16(p, v & 0xFFFF); w16(p + 2, v >> 16); }
static unsigned r16(const u8 *p) { return p[0] | p[1] << 8; }

static const char *file_part(const char *s)
{
    const char *b = s;
    for (; *s; s++)
        if (*s == '\\' || *s == ':' || *s == '/')
            b = s + 1;
    return b;
}

/* a name with its length before it; what follows it */
static u8 *put_name(u8 *p, const char *s)
{
    unsigned n = strlen(s);
    *p = (u8)n;
    memcpy(p + 1, s, n);
    return p + 1 + n;
}
static u8 *put_str(u8 *p, const char *s)
{
    unsigned n = strlen(s) + 1;
    memcpy(p, s, n);
    return p + n;
}

/* the module in d (FOT_ROOM zero bytes); its size */
static u32 build(u8 *d, const struct ttdesc *t, const char *ttf, int hidden)
{
    static const u8 leave[] = { 0xB8, 0x01, 0x4C, 0xCD, 0x21 };     /* MOV AX,4C01h; INT 21h */
    u8 *ne = d + NE, *rt = ne + TABLES, *p;
    char file[64], mod[64];
    strncpy_(file, file_part(ttf), sizeof file - 12);
    for (char *q = file; *q; q++)
        if (*q >= 'a' && *q <= 'z')
            *q -= 'a' - 'A';
    strncpy_(mod, file, sizeof mod);
    for (char *q = mod; *q; q++)
        if (*q == '.')
            *q = 0;

    d[0] = 'M'; d[1] = 'Z';
    w16(d + 2, NE);                 /* bytes in the last page: the DOS program is the header and these */
    w16(d + 4, 1);
    w16(d + 8, 4);                  /* its header: 40h bytes */
    w16(d + 0x0C, 0xFFFF);
    w16(d + 0x10, 0x100);
    w16(d + 0x18, 0x40);
    w32(d + 0x3C, NE);
    memcpy(d + 0x40, leave, sizeof leave);

    ne[0] = 'N'; ne[1] = 'E';
    w16(ne + 2, 0x1005);            /* the linker's version, as in SE's files */
    w16(ne + 0x0C, 0x8000);         /* a library */
    w16(ne + 0x22, TABLES);         /* no segments */
    w16(ne + 0x24, TABLES);
    w16(ne + 0x32, 4);              /* offsets of resources count 16 bytes */
    w16(ne + 0x34, 2);              /* resources */
    ne[0x36] = 2;                   /* Windows */
    w16(ne + 0x3E, 0x300);

    w16(rt, 4);
    w16(rt + 2, 0x8007);            /* RT_FONTDIR, one */
    w16(rt + 4, 1);
    w16(rt + 0x0A, DIR_AT >> 4);    /* its length: below */
    w16(rt + 0x0E, 0x0C50);
    w16(rt + 0x10, 0x2C);           /* its name's place in this table */
    w16(rt + 0x16, 0x80CC);         /* the .TTF file's name, one */
    w16(rt + 0x18, 1);
    w16(rt + 0x1E, TTF_AT >> 4);
    w16(rt + 0x20, TTF_ROOM >> 4);
    w16(rt + 0x22, 0x0C50);
    w16(rt + 0x24, 0x8001);
    p = put_name(rt + 0x2C, "FONTDIR");
    p = put_name(p, mod) + 1;       /* the resources' names end */
    w16(ne + 0x26, (unsigned)(p - ne));
    p = put_name(p, mod) + 3;       /* resident names: the module */
    w16(ne + 0x28, (unsigned)(p - ne));
    w16(ne + 0x2A, (unsigned)(p - ne));
    p = put_name(p, file) + 1;
    w16(ne + 0x04, (unsigned)(p - ne));     /* the entry table: nothing */
    w16(ne + 0x06, 2);
    p += 4;
    w32(ne + 0x2C, (u32)(p - d));   /* non-resident names: the description */
    u8 *q = put_str(p + 1, "FONTRES:") - 1;
    q = put_str(q, t->family) - 1;
    *p = (u8)(q - p - 1);
    w16(ne + 0x20, (unsigned)(q - p) + 3);

    strncpy_((char *)d + TTF_AT, ttf, TTF_ROOM);

    u8 *f = d + INFO;
    w16(d + DIR_AT, 1);
    w16(f, 0x200);
    w16(f + 66, 0x4003 | (hidden ? 0x80 : 0));      /* dfType: a scalable font; 80h: only for this program */
    w16(f + 68, (unsigned)t->upem);
    w16(f + 70, 72);
    w16(f + 72, 72);
    w16(f + 74, (unsigned)t->ascent);
    w16(f + 76, (unsigned)(t->ascent + t->descent - t->upem));
    w16(f + 78, (unsigned)t->gap);
    f[80] = (u8)t->italic;
    w16(f + 83, (unsigned)t->weight);
    w16(f + 88, (unsigned)(t->ascent + t->descent));
    f[90] = (u8)t->pitchfam;
    w16(f + 91, (unsigned)t->avg);
    w16(f + 93, (unsigned)t->max);
    f[95] = 0x1F;
    f[96] = 0xFF;
    f[97] = 1;
    f[98] = 2;
    w32(f + 105, 0x76);
    p = put_str(f + 114, t->family);    /* after an empty device name */
    p = put_str(p, t->full);
    p = put_str(p, t->style);
    w16(f + 2, (unsigned)(p - f));
    w16(rt + 0x0C, (unsigned)(p - (d + DIR_AT) + 15) >> 4);
    return (u32)(p - d + 15) & ~15u;
}

/* hidden: other programs do not see the font. ttf: the font's file, with
 * its path or in the directory path; the .FOT file keeps it as it is given. */
EXPORT BOOL WINAPI CreateScalableFontResourceA(DWORD hidden, LPCSTR fot, LPCSTR ttf, LPCSTR path)
{
    char full[MAX_PATH];
    struct ttdesc t;
    if (!ttf || !fot) {
        SetLastError(fot || hidden || path ? ERROR_ACCESS_DENIED : ERROR_BAD_PATHNAME);
        return FALSE;
    }
    if (GetFileAttributesA(fot) != INVALID_FILE_ATTRIBUTES) {
        SetLastError(0);
        return FALSE;
    }
    unsigned n = path ? strlen(path) : 0;
    if (n + strlen(ttf) + 2 > sizeof full || strlen(ttf) >= TTF_ROOM) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return FALSE;
    }
    if (n)
        memcpy(full, path, n);
    if (n && full[n - 1] != '\\')
        full[n++] = '\\';
    strncpy_(full + n, ttf, sizeof full - n);
    if (GetFileAttributesA(full) == INVALID_FILE_ATTRIBUTES)
        return FALSE;                       /* the file's error */
    SetLastError(0);
    if (!tt_describe(full, &t))
        return FALSE;                       /* no font: no error either */
    u8 *d = mem_alloc(FOT_ROOM);
    DWORD put = 0, len = d ? build(d, &t, path ? ttf : full, hidden != 0) : 0;
    HANDLE h = d ? CreateFileA(fot, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL) : INVALID_HANDLE_VALUE;
    BOOL ok = h != INVALID_HANDLE_VALUE && WriteFile(h, d, len, &put, NULL) && put == len;
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    mem_free(d);
    return ok;
}

static int file_there(char *out, const char *dir, unsigned n, const char *name)
{
    if (n + strlen(name) + 1 > MAX_PATH)
        return 0;
    memcpy(out, dir, n);
    strncpy_(out + n, name, MAX_PATH - n);
    return GetFileAttributesA(out) != INVALID_FILE_ATTRIBUTES;
}

/* the .TTF file that the module d (of the .FOT file path) names, into out:
 * the name as it is, else next to the .FOT file, in the FONTS folder or in
 * the system directory */
int fot_font(const char *path, const u8 *d, u32 len, char *out)
{
    if (len < 0x40 || d[0] != 'M' || d[1] != 'Z')
        return 0;
    u32 ne = r16(d + 0x3C) | (u32)r16(d + 0x3E) << 16;
    if (ne > len || len - ne < 0x40 || d[ne] != 'N' || d[ne + 1] != 'E')
        return 0;
    u32 rt = ne + r16(d + ne + 0x24);
    if (rt + 2 > len || r16(d + rt) > 16)
        return 0;
    unsigned shift = r16(d + rt);
    char name[MAX_PATH] = "";
    for (u32 p = rt + 2; p + 20 <= len && r16(d + p); p += 8 + 12 * r16(d + p + 2))
        if (r16(d + p) == 0x80CC) {
            u32 off = (u32)r16(d + p + 8) << shift, n = 0;
            while (off + n < len && n < sizeof name - 1 && d[off + n])
                n++;
            if (off < len)
                memcpy(name, d + off, n);
            break;
        }
    if (!name[0])
        return 0;
    if (file_there(out, "", 0, name))
        return 1;
    const char *base = file_part(name);
    char dir[MAX_PATH];
    if (file_there(out, path, (unsigned)(file_part(path) - path), base))
        return 1;
    GetWindowsDirectoryA(dir, sizeof dir - 8);
    lstrcatA(dir, "\\FONTS\\");
    if (file_there(out, dir, strlen(dir), base))
        return 1;
    GetSystemDirectoryA(dir, sizeof dir - 1);
    lstrcatA(dir, "\\");
    return file_there(out, dir, strlen(dir), base);
}
