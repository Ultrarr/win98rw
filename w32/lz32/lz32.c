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
#include "../lib/mini.h"
#include <lzexpand.h>

#define malloc mem_alloc_raw
#define free mem_free
#include "../../tools/drvinst/szdd.c"
#undef malloc
#undef free

#define NLZ 16
#define LZBASE 0x400
static struct { u8 *data; u32 len, pos; u8 used, packed; char last; INT fh; } lz[NLZ];

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

static int slot(INT h)
{
    return h >= LZBASE && h < LZBASE + NLZ && lz[h - LZBASE].used ? h - LZBASE : -1;
}

/* the open file h, read whole into a slot; the file is not closed */
static INT take(HANDLE fh)
{
    DWORD hi = 0, n = GetFileSize(fh, &hi);
    if (n == INVALID_FILE_SIZE || hi || n >= (32u << 20))
        return LZERROR_READ;
    u8 *b = mem_alloc_raw(n + 1);
    DWORD got = 0;
    if (!b)
        return LZERROR_GLOBALLOC;
    SetFilePointer(fh, 0, NULL, FILE_BEGIN);
    if (!ReadFile(fh, b, n, &got, NULL) || got != n) {
        mem_free(b);
        return LZERROR_READ;
    }
    int i = 0;
    while (i < NLZ && lz[i].used)
        i++;
    if (i == NLZ) {
        mem_free(b);
        return LZERROR_GLOBALLOC;
    }
    lz[i].packed = 0;
    lz[i].last = 0;
    if (szdd_is(b, n)) {
        unsigned char *x;
        unsigned long xn;
        lz[i].last = szdd_last_char(b, n);
        if (szdd_expand(b, n, &x, &xn)) {
            mem_free(b);
            return LZERROR_BADINHANDLE;
        }
        mem_free(b);
        b = x;
        n = (u32)xn;
        lz[i].packed = 1;
    }
    lz[i].data = b;
    lz[i].len = n;
    lz[i].pos = 0;
    lz[i].used = 1;
    lz[i].fh = 0;
    return LZBASE + i;
}

EXPORT INT WINAPI LZStart(void) { return 1; }
EXPORT VOID WINAPI LZDone(void) {}

EXPORT INT WINAPI LZInit(INT hf)
{
    if (hf == HFILE_ERROR || !hf)
        return LZERROR_BADINHANDLE;
    INT r = take((HANDLE)(INT_PTR)hf);
    if (r < LZBASE)
        return r;
    int i = r - LZBASE;
    if (!lz[i].packed) {
        /* not packed: the file's own handle, as on Windows, at its start */
        mem_free(lz[i].data);
        lz[i].data = NULL;
        lz[i].used = 0;
        _llseek(hf, 0, 0);
        return hf;
    }
    lz[i].fh = hf;     /* LZClose closes it */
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
            for (char *p = alt; *p; p++)
                if (*p == '.')
                    dot = p;
                else if (*p == '\\' || *p == '/' || *p == ':')
                    dot = NULL;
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
    int i = slot(h);
    if (i < 0)
        return h > 0 && h < LZBASE ? (INT)_lread(h, buf, (UINT)n) : LZERROR_BADINHANDLE;
    if (n < 0)
        return LZERROR_BADVALUE;
    u32 left = lz[i].pos < lz[i].len ? lz[i].len - lz[i].pos : 0;
    u32 k = (u32)n < left ? (u32)n : left;
    memcpy(buf, lz[i].data + lz[i].pos, k);
    lz[i].pos += k;
    return (INT)k;
}

EXPORT LONG WINAPI LZSeek(INT h, LONG off, INT origin)
{
    int i = slot(h);
    if (i < 0)
        return h > 0 && h < LZBASE ? _llseek(h, off, origin) : LZERROR_BADINHANDLE;
    LONG base = origin == 0 ? 0 : origin == 1 ? (LONG)lz[i].pos : origin == 2 ? (LONG)lz[i].len : -1;
    if (base < 0 || base + off < 0 || base + off > (LONG)lz[i].len)
        return LZERROR_BADVALUE;
    lz[i].pos = (u32)(base + off);
    return (LONG)lz[i].pos;
}

EXPORT VOID WINAPI LZClose(INT h)
{
    int i = slot(h);
    if (i < 0) {
        if (h > 0 && h < LZBASE)
            _lclose(h);
        return;
    }
    mem_free(lz[i].data);
    lz[i].data = NULL;
    lz[i].used = 0;
    if (lz[i].fh)
        _lclose(lz[i].fh);
    lz[i].fh = 0;
}

/* the source (an LZ handle or a plain file) expanded into the open
 * destination file; the number of bytes written */
EXPORT LONG WINAPI LZCopy(INT src, INT dst)
{
    int i = slot(src), opened = 0;
    if (i < 0) {
        /* a file handle: read it whole without taking it over */
        INT h = take((HANDLE)(INT_PTR)src);
        if (h < 0)
            return h;
        i = slot(h);
        opened = 1;
    }
    DWORD put = 0;
    u32 n = lz[i].len - (lz[i].pos < lz[i].len ? lz[i].pos : lz[i].len);
    BOOL ok = WriteFile((HANDLE)(INT_PTR)dst, lz[i].data + lz[i].pos, n, &put, NULL) && put == n;
    lz[i].pos += n;
    if (opened)
        LZClose(LZBASE + i);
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
