/* LZ32.DLL for win98rw: reading files packed by COMPRESS.EXE (the SZDD
 * format, docs/cleanroom/szdd.md), as the Win32 SDK's LZ functions
 * describe it. Installers of the time (System Shock's INST32.EXE,
 * Warcraft II's autorun) expand their files with it.
 *
 * An LZ handle is the file read whole and expanded when it was packed,
 * so that LZSeek can go anywhere; a file that is not packed is read as
 * it is. Handles count from 400h (LZ_TABLE_BIAS), as on Windows, so they
 * are not taken for file handles; the DLL is loaded into each process,
 * so the table is the process's own. Files up to 32 MiB.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/szddfile.h"
#include <lzexpand.h>

#define NLZ 16
#define LZBASE 0x400
static struct lz {
    u8 *data;                           /* 0: free */
    DWORD len, pos;
    int packed;
    INT fh;                             /* the file LZClose closes, or 0 */
} lz[NLZ];

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

static struct lz *slot(INT h)
{
    return h >= LZBASE && h < LZBASE + NLZ && lz[h - LZBASE].data ? &lz[h - LZBASE] : NULL;
}

static void drop(struct lz *z)
{
    mem_free(z->data);
    memset(z, 0, sizeof *z);
}

/* the open file fh, read whole into a slot (its handle, or an error); the
 * file is not closed */
static INT take(HANDLE fh)
{
    static const INT err[] = { [FILE_READ] = LZERROR_READ, [FILE_MEMORY] = LZERROR_GLOBALLOC, [FILE_PACKED] = LZERROR_BADINHANDLE };
    struct lz *z = lz;
    while (z < lz + NLZ && z->data)
        z++;
    if (z == lz + NLZ)
        return LZERROR_GLOBALLOC;
    int e = read_expanded(fh, 32u << 20, &z->data, &z->len, &z->packed);
    return e ? err[e] : LZBASE + (INT)(z - lz);
}

EXPORT INT WINAPI LZStart(void) { return 1; }
EXPORT VOID WINAPI LZDone(void) {}

EXPORT INT WINAPI LZInit(INT hf)
{
    if (hf == HFILE_ERROR || !hf)
        return LZERROR_BADINHANDLE;
    INT r = take((HANDLE)(INT_PTR)hf);
    struct lz *z = slot(r);
    if (!z)
        return r;
    if (!z->packed) {
        /* not packed: the file's own handle, as on Windows, at its start */
        drop(z);
        _llseek(hf, 0, 0);
        return hf;
    }
    z->fh = hf;
    return r;
}

/* the name a packed file expands to: the last character of the name,
 * written as "_" by COMPRESS /R, comes from the file's header */
static void expanded_name(char *name, char last)
{
    if (!last)
        return;
    char *end = name + strlen(name);
    if (end > name && end[-1] == '_') {
        int lower = 0;
        for (char *p = name; *p; p++)
            lower |= *p >= 'a' && *p <= 'z';
        end[-1] = lower && last >= 'A' && last <= 'Z' ? (char)(last + 32) : last;
    }
}

EXPORT INT WINAPI GetExpandedNameA(LPSTR src, LPSTR out)
{
    HANDLE f = CreateFileA(src, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return LZERROR_BADINHANDLE;
    u8 hd[14];
    DWORD got = 0;
    ReadFile(f, hd, sizeof hd, &got, NULL);
    CloseHandle(f);
    lstrcpyA(out, src);
    expanded_name(out, szdd_last_char(hd, got));
    return 1;
}

/* LZOpenFile: opens with OpenFile; for reading, the LZ handle of the
 * (expanded) file; with OF_EXIST, OF_DELETE or for writing, what
 * OpenFile gave. Packed files are found under their packed name too
 * ("FILE.EX_" for "FILE.EXE"). */
EXPORT INT WINAPI LZOpenFileA(LPSTR name, LPOFSTRUCT of, WORD style)
{
    HFILE h = OpenFile(name, of, style);
    if (h == HFILE_ERROR && !(style & (OF_CREATE | OF_WRITE | OF_READWRITE | OF_DELETE))) {
        char alt[MAX_PATH];
        int n = lstrlenA(name);
        if (n > 0 && n < MAX_PATH - 1) {
            lstrcpyA(alt, name);
            char *dot = NULL;
            for (char *p = alt + (path_base(alt) - alt); *p; p++)
                if (*p == '.')
                    dot = p;
            if (dot && strlen(dot) == 4)
                alt[n - 1] = '_';
            else if (dot && strlen(dot) < 4)
                alt[n] = '_', alt[n + 1] = 0;
            else if (!dot)
                lstrcatA(alt, "._");
            h = OpenFile(alt, of, style);
        }
    }
    if (h == HFILE_ERROR)
        return LZERROR_BADINHANDLE;
    if (style & (OF_EXIST | OF_DELETE | OF_PARSE) || (style & (OF_WRITE | OF_READWRITE | OF_CREATE)))
        return h;
    INT r = take((HANDLE)(INT_PTR)h);
    _lclose(h);
    return r;
}

EXPORT INT WINAPI LZRead(INT h, LPSTR buf, INT n)
{
    struct lz *z = slot(h);
    if (!z)
        return h > 0 && h < LZBASE ? (INT)_lread(h, buf, (UINT)n) : LZERROR_BADINHANDLE;
    if (n < 0)
        return LZERROR_BADVALUE;
    DWORD k = (DWORD)n < z->len - z->pos ? (DWORD)n : z->len - z->pos;
    memcpy(buf, z->data + z->pos, k);
    z->pos += k;
    return (INT)k;
}

EXPORT LONG WINAPI LZSeek(INT h, LONG off, INT origin)
{
    struct lz *z = slot(h);
    if (!z)
        return h > 0 && h < LZBASE ? _llseek(h, off, origin) : LZERROR_BADINHANDLE;
    LONG base = origin == 0 ? 0 : origin == 1 ? (LONG)z->pos : origin == 2 ? (LONG)z->len : -1;
    if (base < 0 || base + off < 0 || base + off > (LONG)z->len)
        return LZERROR_BADVALUE;
    z->pos = (DWORD)(base + off);
    return (LONG)z->pos;
}

EXPORT VOID WINAPI LZClose(INT h)
{
    struct lz *z = slot(h);
    if (z)
        h = z->fh, drop(z);
    if (h > 0 && (z || h < LZBASE))
        _lclose(h);
}

/* the source (an LZ handle or a plain file) expanded into the open
 * destination file; the number of bytes written */
EXPORT LONG WINAPI LZCopy(INT src, INT dst)
{
    struct lz *z = slot(src), *own = NULL;
    if (!z) {
        /* a file handle: read it whole without taking it over */
        INT h = take((HANDLE)(INT_PTR)src);
        if (!(z = own = slot(h)))
            return h;
    }
    DWORD put = 0, n = z->len - z->pos;
    BOOL ok = WriteFile((HANDLE)(INT_PTR)dst, z->data + z->pos, n, &put, NULL) && put == n;
    z->pos += n;
    if (own)
        drop(own);
    return ok ? (LONG)put : LZERROR_WRITE;
}

EXPORT LONG WINAPI CopyLZFile(INT src, INT dst) { return LZCopy(src, dst); }

/* the Unicode forms fail on Windows 98 */
EXPORT INT WINAPI GetExpandedNameW(LPWSTR src, LPWSTR out)
{
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return LZERROR_BADINHANDLE;
}
EXPORT INT WINAPI LZOpenFileW(LPWSTR name, LPOFSTRUCT of, WORD style)
{
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return LZERROR_BADINHANDLE;
}
