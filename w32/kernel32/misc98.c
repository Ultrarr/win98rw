/* KERNEL32.DLL for win98rw: Windows 98 calls that programs of the time
 * import and we did not have (found by comparing our exports with the
 * imports of game CDs and Windows 98 programs, tools/apigap.py): the
 * unsuffixed lstr names, local atoms, critical section and handle
 * helpers, local and global memory flags, serial port strings, date,
 * time, calendar and currency formats, Toolhelp thread and heap lists.
 * Written from the Win32 SDK reference.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

/* --------------------------------------------- lstr without the suffix
 * Windows 95's KERNEL32 kept these names next to the A ones; programs
 * built with old import libraries still use them. */
#undef lstrlen
#undef lstrcpy
#undef lstrcpyn
#undef lstrcat
#undef lstrcmp
#undef lstrcmpi
EXPORT int WINAPI lstrlen(LPCSTR s) { return lstrlenA(s); }
EXPORT LPSTR WINAPI lstrcpy(LPSTR d, LPCSTR s) { return lstrcpyA(d, s); }
EXPORT LPSTR WINAPI lstrcpyn(LPSTR d, LPCSTR s, int n) { return lstrcpynA(d, s, n); }
EXPORT LPSTR WINAPI lstrcat(LPSTR d, LPCSTR s) { return lstrcatA(d, s); }
EXPORT int WINAPI lstrcmp(LPCSTR a, LPCSTR b) { return lstrcmpA(a, b); }
EXPORT int WINAPI lstrcmpi(LPCSTR a, LPCSTR b) { return lstrcmpiA(a, b); }

/* ---------------------------------------------------------- local atoms
 * A table of the process's own (AddAtom, FindAtom ...), next to the global
 * one of compat.c. KERNEL32's data is shared by all processes, so each
 * entry carries its process, and a process's atoms go when it ends (the
 * entries of a process that is gone are taken again). Atoms are C000h
 * and up, as global ones; InitAtomTable's size is a hint only. */
#define LATOMS 256
static struct { u32 pid; u16 refs; char name[64]; } latoms[LATOMS];

static int latom_find(LPCSTR s)
{
    u32 pid = GetCurrentProcessId();
    for (int i = 0; i < LATOMS; i++)
        if (latoms[i].refs && latoms[i].pid == pid && !lstrcmpiA(latoms[i].name, s))
            return i;
    return -1;
}

static int latom_index(ATOM a)
{
    u32 i = (u32)a - 0xC000;
    if (a < 0xC000 || i >= LATOMS || !latoms[i].refs || latoms[i].pid != GetCurrentProcessId())
        return -1;
    return (int)i;
}

EXPORT BOOL WINAPI InitAtomTable(DWORD n) { (void)n; return TRUE; }

EXPORT ATOM WINAPI FindAtomA(LPCSTR s)
{
    ATOM a;
    if (k32_atom_int(s, &a))
        return a;
    int i = latom_find(s);
    if (i < 0) {
        SETERR(ERROR_FILE_NOT_FOUND);
        return 0;
    }
    return (ATOM)(0xC000 + i);
}

EXPORT ATOM WINAPI AddAtomA(LPCSTR s)
{
    ATOM a;
    if (k32_atom_int(s, &a))
        return a;
    if (!s || !s[0] || lstrlenA(s) >= (int)sizeof latoms[0].name) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int i = latom_find(s);
    if (i >= 0) {
        latoms[i].refs++;
        return (ATOM)(0xC000 + i);
    }
    for (i = 0; i < LATOMS; i++)
        if (!latoms[i].refs || !k32_proc_alive(latoms[i].pid)) {
            lstrcpynA(latoms[i].name, s, sizeof latoms[i].name);
            latoms[i].pid = GetCurrentProcessId();
            latoms[i].refs = 1;
            return (ATOM)(0xC000 + i);
        }
    SETERR(ERROR_NOT_ENOUGH_MEMORY);
    return 0;
}

EXPORT ATOM WINAPI DeleteAtom(ATOM a)
{
    if (a < 0xC000)
        return 0;                   /* an integer atom: nothing to free */
    int i = latom_index(a);
    if (i < 0) {
        SETERR(ERROR_INVALID_HANDLE);
        return a;
    }
    latoms[i].refs--;
    return 0;
}

EXPORT UINT WINAPI GetAtomNameA(ATOM a, LPSTR buf, int n)
{
    char tmp[8];
    const char *s;
    if (!buf || n <= 0) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (a < 0xC000) {
        if (!a) {
            SETERR(ERROR_INVALID_PARAMETER);
            return 0;
        }
        u32 v = a;
        int k = 7;
        tmp[k] = 0;
        do tmp[--k] = (char)('0' + v % 10); while ((v /= 10) && k > 1);
        tmp[--k] = '#';
        s = tmp + k;
    } else {
        int i = latom_index(a);
        if (i < 0) {
            SETERR(ERROR_INVALID_HANDLE);
            return 0;
        }
        s = latoms[i].name;
    }
    lstrcpynA(buf, s, n);
    return (UINT)lstrlenA(buf);
}

/* -------------------------------------- critical sections and handles */

EXPORT VOID WINAPI ReinitializeCriticalSection(LPCRITICAL_SECTION cs) { InitializeCriticalSection(cs); }
EXPORT VOID WINAPI UninitializeCriticalSection(LPCRITICAL_SECTION cs) { DeleteCriticalSection(cs); }
/* Windows 9x: lets other processes use the section. Ours live where the
 * program put them; a section in shared memory works across processes
 * as it is (the owner is a thread id). */
EXPORT VOID WINAPI MakeCriticalSectionGlobal(LPCRITICAL_SECTION cs) { (void)cs; }

/* Windows 9x: makes a handle valid in every process. Our handles belong
 * to their process; the handle keeps working in its own (our choice). */
EXPORT HANDLE WINAPI ConvertToGlobalHandle(HANDLE h)
{
    if (!h || h == INVALID_HANDLE_VALUE) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return h;
}

/* Windows 9x: a "service" process is left out of the Close Program list
 * and lives on through a logoff. Recorded, the list is USER32's. */
EXPORT DWORD WINAPI RegisterServiceProcess(DWORD pid, DWORD type)
{
    if (type > 1) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    (void)pid;
    return 1;
}

EXPORT VOID WINAPI FreeLibraryAndExitThread(HMODULE m, DWORD code)
{
    FreeLibrary(m);
    ExitThread(code);
}

/* ------------------------------------------- local and global memory
 * Our local and global handles are the blocks' addresses (api.c): there
 * is no lock count and nothing moves, so these answer for fixed blocks. */
EXPORT HLOCAL WINAPI LocalHandle(LPCVOID p) { return (HLOCAL)p; }
EXPORT UINT WINAPI LocalFlags(HLOCAL h)
{
    if (!h || HeapSize(GetProcessHeap(), 0, h) == (SIZE_T)-1) {
        SETERR(ERROR_INVALID_HANDLE);
        return LMEM_INVALID_HANDLE;
    }
    return 0;
}
EXPORT SIZE_T WINAPI LocalCompact(UINT n) { (void)n; return HeapCompact(GetProcessHeap(), 0); }
EXPORT SIZE_T WINAPI LocalShrink(HLOCAL h, UINT n) { (void)h; (void)n; return 0x10000; }
EXPORT VOID WINAPI GlobalFix(HGLOBAL h) { (void)h; }
EXPORT VOID WINAPI GlobalUnfix(HGLOBAL h) { (void)h; }
EXPORT LPVOID WINAPI GlobalWire(HGLOBAL h) { return GlobalLock(h); }
EXPORT BOOL WINAPI GlobalUnWire(HGLOBAL h) { return GlobalUnlock(h); }
EXPORT BOOL WINAPI IsBadHugeReadPtr(LPCVOID p, UINT_PTR n) { return IsBadReadPtr(p, n); }
EXPORT BOOL WINAPI IsBadHugeWritePtr(LPVOID p, UINT_PTR n) { return IsBadWritePtr(p, n); }

EXPORT DWORD WINAPI GetProcessHeaps(DWORD n, PHANDLE h)
{
    if (n >= 1 && h)
        h[0] = GetProcessHeap();
    return 1;
}

/* ------------------------------------------------- serial port strings
 * BuildCommDCB fills a DCB from a MODE-style string; it works without a
 * port ("COM1: baud=9600 parity=N data=8 stop=1" or "96,n,8,1"). */
static int word_eq(const char *p, const char *w, int n)
{
    for (int i = 0; i < n; i++)
        if ((p[i] | 0x20) != w[i])
            return 0;
    return 1;
}

static DWORD baud_of(DWORD v)
{
    /* MODE's two-digit short forms */
    switch (v) {
    case 11: return 110;
    case 15: return 150;
    case 30: return 300;
    case 60: return 600;
    case 12: return 1200;
    case 24: return 2400;
    case 48: return 4800;
    case 96: return 9600;
    case 19: return 19200;
    }
    return v;
}

static int parity_of(char c)
{
    switch (c | 0x20) {
    case 'n': return NOPARITY;
    case 'o': return ODDPARITY;
    case 'e': return EVENPARITY;
    case 'm': return MARKPARITY;
    case 's': return SPACEPARITY;
    }
    return -1;
}

static BOOL build_dcb(LPCSTR s, LPDCB d, LPCOMMTIMEOUTS to)
{
    if (!s || !d) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const char *p = s;
    while (*p == ' ')
        p++;
    if (word_eq(p, "com", 3) || word_eq(p, "lpt", 3)) {     /* "COM1:" in front */
        p += 3;
        while (*p >= '0' && *p <= '9')
            p++;
        if (*p == ':')
            p++;
    }
    while (*p == ' ')
        p++;
    d->DCBlength = sizeof *d;
    d->fBinary = 1;
    if (*p >= '0' && *p <= '9') {   /* baud[,parity[,data[,stop[,x|p]]]] */
        DWORD v = 0;
        while (*p >= '0' && *p <= '9')
            v = v * 10 + (DWORD)(*p++ - '0');
        d->BaudRate = baud_of(v);
        if (*p == ',' && *++p != ',' && *p) {
            int par = parity_of(*p++);
            if (par < 0)
                goto bad;
            d->Parity = (BYTE)par;
            d->fParity = par != NOPARITY;
        }
        if (*p == ',' && *++p != ',' && *p) {
            if (*p < '4' || *p > '8')
                goto bad;
            d->ByteSize = (BYTE)(*p++ - '0');
        }
        if (*p == ',' && *++p != ',' && *p) {
            if (p[0] == '1' && p[1] == '.' && p[2] == '5')
                d->StopBits = ONE5STOPBITS, p += 3;
            else if (*p == '1' || *p == '2')
                d->StopBits = *p++ == '1' ? ONESTOPBIT : TWOSTOPBITS;
            else
                goto bad;
        }
        if (*p == ',' && *++p) {
            char c = (char)(*p++ | 0x20);
            d->fOutX = d->fInX = c == 'x';
            d->fOutxCtsFlow = c == 'p';
            d->fOutxDsrFlow = c == 'p';
            d->fDtrControl = c == 'p' ? DTR_CONTROL_HANDSHAKE : DTR_CONTROL_ENABLE;
            d->fRtsControl = c == 'p' ? RTS_CONTROL_HANDSHAKE : RTS_CONTROL_ENABLE;
        }
        while (*p == ' ')
            p++;
        if (*p)
            goto bad;
        return TRUE;
    }
    while (*p) {                    /* key=value ... */
        const char *k = p;
        while (*p && *p != '=' && *p != ' ')
            p++;
        int kn = (int)(p - k);
        if (*p != '=')
            goto bad;
        const char *v = ++p;
        while (*p && *p != ' ')
            p++;
        int vn = (int)(p - v);
        DWORD num = 0;
        int digits = 0;
        while (digits < vn && v[digits] >= '0' && v[digits] <= '9')
            num = num * 10 + (DWORD)(v[digits++] - '0');
        int isnum = vn > 0 && digits == vn;
        int on = vn == 2 && word_eq(v, "on", 2);
        int off = vn == 3 && word_eq(v, "off", 3);
        if (kn == 4 && word_eq(k, "baud", 4)) {
            if (!isnum || !num)
                goto bad;
            d->BaudRate = baud_of(num);
        }
        else if (kn == 6 && word_eq(k, "parity", 6)) {
            int par = vn == 1 ? parity_of(*v) : -1;
            if (par < 0)
                goto bad;
            d->Parity = (BYTE)par;
            d->fParity = par != NOPARITY;
        } else if (kn == 4 && word_eq(k, "data", 4)) {
            if (!isnum || num < 4 || num > 8)
                goto bad;
            d->ByteSize = (BYTE)num;
        } else if (kn == 4 && word_eq(k, "stop", 4)) {
            if (vn == 3 && v[0] == '1' && v[1] == '.' && v[2] == '5')
                d->StopBits = ONE5STOPBITS;
            else if (isnum && (num == 1 || num == 2))
                d->StopBits = num == 1 ? ONESTOPBIT : TWOSTOPBITS;
            else
                goto bad;
        } else if (kn == 2 && word_eq(k, "to", 2) && (on || off)) {
            if (to) {
                memset(to, 0, sizeof *to);
                if (on)
                    to->ReadTotalTimeoutConstant = to->WriteTotalTimeoutConstant = 60000;
            }
        } else if (kn == 3 && word_eq(k, "xon", 3) && (on || off))
            d->fOutX = d->fInX = on;
        else if (kn == 4 && word_eq(k, "odsr", 4) && (on || off))
            d->fOutxDsrFlow = on;
        else if (kn == 4 && word_eq(k, "octs", 4) && (on || off))
            d->fOutxCtsFlow = on;
        else if (kn == 3 && word_eq(k, "dtr", 3))
            d->fDtrControl = on ? DTR_CONTROL_ENABLE : off ? DTR_CONTROL_DISABLE : DTR_CONTROL_HANDSHAKE;
        else if (kn == 3 && word_eq(k, "rts", 3))
            d->fRtsControl = on ? RTS_CONTROL_ENABLE : off ? RTS_CONTROL_DISABLE
                             : vn == 2 && word_eq(v, "hs", 2) ? RTS_CONTROL_HANDSHAKE : RTS_CONTROL_TOGGLE;
        else if (kn == 4 && word_eq(k, "idsr", 4) && (on || off))
            d->fDsrSensitivity = on;
        else
            goto bad;
        while (*p == ' ')
            p++;
    }
    return TRUE;
bad:
    SETERR(ERROR_INVALID_PARAMETER);
    return FALSE;
}

EXPORT BOOL WINAPI BuildCommDCBA(LPCSTR s, LPDCB d) { return build_dcb(s, d, NULL); }
EXPORT BOOL WINAPI BuildCommDCBAndTimeoutsA(LPCSTR s, LPDCB d, LPCOMMTIMEOUTS t) { return build_dcb(s, d, t); }

/* --------------------------------------------- dates, times, calendars */

static BOOL enum_fmt(void *fn, LCID lcid, const LCTYPE *types, int n, int ex)
{
    if (!fn) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    char b[80];
    for (int i = 0; i < n; i++) {
        if (!GetLocaleInfoA(lcid, types[i], b, sizeof b))
            continue;
        BOOL go = ex ? ((DATEFMT_ENUMPROCEXA)fn)(b, CAL_GREGORIAN) : ((DATEFMT_ENUMPROCA)fn)(b);
        if (!go)
            break;
    }
    return TRUE;
}

EXPORT BOOL WINAPI EnumDateFormatsA(DATEFMT_ENUMPROCA fn, LCID lcid, DWORD flags)
{
    LCTYPE t = flags & DATE_LONGDATE ? LOCALE_SLONGDATE : LOCALE_SSHORTDATE;
    return enum_fmt((void *)fn, lcid, &t, 1, 0);
}
EXPORT BOOL WINAPI EnumDateFormatsExA(DATEFMT_ENUMPROCEXA fn, LCID lcid, DWORD flags)
{
    LCTYPE t = flags & DATE_LONGDATE ? LOCALE_SLONGDATE : LOCALE_SSHORTDATE;
    return enum_fmt((void *)fn, lcid, &t, 1, 1);
}
EXPORT BOOL WINAPI EnumTimeFormatsA(TIMEFMT_ENUMPROCA fn, LCID lcid, DWORD flags)
{
    (void)flags;
    LCTYPE t = LOCALE_STIMEFORMAT;
    return enum_fmt((void *)fn, lcid, &t, 1, 0);
}

/* Only the Gregorian calendar (CAL_GREGORIAN, 1), as an English or
 * Russian Windows 98 has; the names come from the locale. */
static LCTYPE cal_lctype(CALTYPE t)
{
    if (t >= CAL_SDAYNAME1 && t <= CAL_SDAYNAME7)
        return LOCALE_SDAYNAME1 + (t - CAL_SDAYNAME1);
    if (t >= CAL_SABBREVDAYNAME1 && t <= CAL_SABBREVDAYNAME7)
        return LOCALE_SABBREVDAYNAME1 + (t - CAL_SABBREVDAYNAME1);
    if (t >= CAL_SMONTHNAME1 && t <= CAL_SMONTHNAME12)
        return LOCALE_SMONTHNAME1 + (t - CAL_SMONTHNAME1);
    if (t >= CAL_SABBREVMONTHNAME1 && t <= CAL_SABBREVMONTHNAME12)
        return LOCALE_SABBREVMONTHNAME1 + (t - CAL_SABBREVMONTHNAME1);
    switch (t) {
    case CAL_SSHORTDATE: return LOCALE_SSHORTDATE;
    case CAL_SLONGDATE: return LOCALE_SLONGDATE;
    }
    return 0;
}

EXPORT int WINAPI GetCalendarInfoA(LCID lcid, CALID cal, CALTYPE t, LPSTR out, int n, LPDWORD val)
{
    int num = (t & CAL_RETURN_NUMBER) != 0;
    t &= ~(CAL_RETURN_NUMBER | CAL_NOUSEROVERRIDE | CAL_USE_CP_ACP);
    if (cal != CAL_GREGORIAN && cal != ENUM_ALL_CALENDARS) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (t == CAL_ICALINTVALUE || t == CAL_ITWODIGITYEARMAX) {
        DWORD v = t == CAL_ICALINTVALUE ? CAL_GREGORIAN : 2029;
        if (num) {
            if (val)
                *val = v;
            return sizeof(DWORD);
        }
        char b[8];
        int k = 0;
        char d[8];
        do d[k++] = (char)('0' + v % 10); while (v /= 10);
        for (int i = 0; i < k; i++)
            b[i] = d[k - 1 - i];
        b[k] = 0;
        if (n && out)
            lstrcpynA(out, b, n);
        return k + 1;
    }
    if (t == CAL_SCALNAME) {
        if (n && out)
            lstrcpynA(out, "Gregorian Calendar", n);
        return 19;
    }
    if (t == CAL_SERASTRING) {
        if (n && out)
            out[0] = 0;
        return 1;
    }
    LCTYPE lt = cal_lctype(t);
    if (!lt) {
        SETERR(ERROR_INVALID_FLAGS);
        return 0;
    }
    return GetLocaleInfoA(lcid, lt, out, n);
}

EXPORT BOOL WINAPI EnumCalendarInfoA(CALINFO_ENUMPROCA fn, LCID lcid, CALID cal, CALTYPE t)
{
    char b[80];
    if (!fn) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if ((cal == CAL_GREGORIAN || cal == ENUM_ALL_CALENDARS) && GetCalendarInfoA(lcid, CAL_GREGORIAN, t, b, sizeof b, NULL))
        fn(b);
    return TRUE;
}

EXPORT BOOL WINAPI EnumCalendarInfoExA(CALINFO_ENUMPROCEXA fn, LCID lcid, CALID cal, CALTYPE t)
{
    char b[80];
    if (!fn) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if ((cal == CAL_GREGORIAN || cal == ENUM_ALL_CALENDARS) && GetCalendarInfoA(lcid, CAL_GREGORIAN, t, b, sizeof b, NULL))
        fn(b, CAL_GREGORIAN);
    return TRUE;
}

/* --------------------------------------------------- currency format
 * The number is formatted by GetNumberFormatA (digits, grouping,
 * separators); the symbol and the sign go around it by the 4 positive
 * and 16 negative orders of the SDK's CURRENCYFMT. */
static UINT loc_num(LCID lcid, LCTYPE t, UINT def)
{
    char b[16];
    if (!GetLocaleInfoA(lcid, t, b, sizeof b) || b[0] < '0' || b[0] > '9')
        return def;
    UINT v = 0;
    for (char *p = b; *p >= '0' && *p <= '9'; p++)
        v = v * 10 + (UINT)(*p - '0');
    return v;
}

EXPORT int WINAPI GetCurrencyFormatA(LCID lcid, DWORD flags, LPCSTR value, const CURRENCYFMTA *f, LPSTR out, int n)
{
    char dec[8], thou[8], grp[16], sym[16];
    CURRENCYFMTA lf;
    if (!value || n < 0 || (n && !out) || (f && (flags & LOCALE_NOUSEROVERRIDE))) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!f) {
        lf.NumDigits = loc_num(lcid, LOCALE_ICURRDIGITS, 2);
        lf.LeadingZero = loc_num(lcid, LOCALE_ILZERO, 1);
        if (!GetLocaleInfoA(lcid, LOCALE_SMONGROUPING, grp, sizeof grp))
            grp[0] = '3', grp[1] = 0;
        lf.Grouping = (UINT)(grp[0] - '0');
        if (!GetLocaleInfoA(lcid, LOCALE_SMONDECIMALSEP, dec, sizeof dec))
            dec[0] = '.', dec[1] = 0;
        if (!GetLocaleInfoA(lcid, LOCALE_SMONTHOUSANDSEP, thou, sizeof thou))
            thou[0] = ',', thou[1] = 0;
        if (!GetLocaleInfoA(lcid, LOCALE_SCURRENCY, sym, sizeof sym))
            sym[0] = '$', sym[1] = 0;
        lf.lpDecimalSep = dec;
        lf.lpThousandSep = thou;
        lf.lpCurrencySymbol = sym;
        lf.NegativeOrder = loc_num(lcid, LOCALE_INEGCURR, 0);
        lf.PositiveOrder = loc_num(lcid, LOCALE_ICURRENCY, 0);
        f = &lf;
    }
    if (f->PositiveOrder > 3 || f->NegativeOrder > 15) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int neg = value[0] == '-';
    NUMBERFMTA nf = { f->NumDigits, f->LeadingZero, f->Grouping, f->lpDecimalSep, f->lpThousandSep, 0 };
    char num[96], res[160];
    if (!GetNumberFormatA(lcid, 0, value + neg, &nf, num, sizeof num))
        return 0;
    /* $ = symbol, n = number, - = sign, space and brackets as listed */
    static const char *const pos[4] = { "$n", "n$", "$ n", "n $" };
    static const char *const negs[16] = { "($n)", "-$n", "$-n", "$n-", "(n$)", "-n$", "n-$", "n$-",
                                          "-n $", "-$ n", "n $-", "$ n-", "$ -n", "n- $", "($ n)", "(n $)" };
    const char *pat = neg ? negs[f->NegativeOrder] : pos[f->PositiveOrder];
    char *o = res;
    for (const char *p = pat; *p; p++) {
        const char *s = *p == '$' ? f->lpCurrencySymbol : *p == 'n' ? num : NULL;
        if (s)
            while (*s && o < res + sizeof res - 1)
                *o++ = *s++;
        else if (o < res + sizeof res - 1)
            *o++ = *p;
    }
    *o = 0;
    int len = lstrlenA(res) + 1;
    if (!n)
        return len;
    if (len > n) {
        SETERR(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    memcpy(out, res, (u32)len);
    return len;
}

/* ------------------------------------------------------- code pages */

EXPORT BOOL WINAPI GetCPInfoExA(UINT cp, DWORD flags, LPCPINFOEXA ci)
{
    CPINFO c;
    (void)flags;
    if (!ci) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (cp == CP_ACP)
        cp = GetACP();
    else if (cp == CP_OEMCP)
        cp = GetOEMCP();
    if (!GetCPInfo(cp, &c))
        return FALSE;
    memset(ci, 0, sizeof *ci);
    ci->MaxCharSize = c.MaxCharSize;
    memcpy(ci->DefaultChar, c.DefaultChar, sizeof ci->DefaultChar);
    memcpy(ci->LeadByte, c.LeadByte, sizeof ci->LeadByte);
    ci->UnicodeDefaultChar = '?';
    ci->CodePage = cp;
    char *o = ci->CodePageName, d[8];
    int k = 0;
    UINT v = cp;
    do d[k++] = (char)('0' + v % 10); while (v /= 10);
    while (k)
        *o++ = d[--k];
    const char *name = cp == 1251 ? "  (ANSI - Cyrillic)" : cp == 1252 ? "  (ANSI - Latin I)"
                     : cp == 866 ? "  (OEM - Russian)" : cp == 437 ? "  (OEM - United States)"
                     : cp == 850 ? "  (OEM - Multilingual Latin I)" : "";
    lstrcpynA(o, name, (int)(sizeof ci->CodePageName - (u32)(o - ci->CodePageName)));
    return TRUE;
}

/* The single-byte code pages we have hold no compatibility zone,
 * ligatures or native digits to fold: the string comes back as it is. */
EXPORT int WINAPI FoldStringA(DWORD flags, LPCSTR src, int ns, LPSTR dst, int nd)
{
    if (!src || !flags || nd < 0 || (nd && !dst) || (flags & MAP_PRECOMPOSED && flags & MAP_COMPOSITE)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int len = ns < 0 ? lstrlenA(src) + 1 : ns;
    if (!nd)
        return len;
    if (len > nd) {
        SETERR(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    memmove(dst, src, (u32)len);
    return len;
}

/* VerLanguageNameA: KERNEL32 has it on Windows 9x (VERSION.DLL calls it).
 * The name of the language in the user's language, as the locale has it;
 * a language we have no locale for is "Language Neutral" (an
 * unknown language, the SDK says). */
EXPORT DWORD WINAPI VerLanguageNameA(DWORD lang, LPSTR out, DWORD n)
{
    char b[80];
    if (!GetLocaleInfoA(MAKELCID(lang, SORT_DEFAULT), LOCALE_SLANGUAGE, b, sizeof b))
        lstrcpynA(b, "Language Neutral", sizeof b);
    if (out && n)
        lstrcpynA(out, b, (int)n);
    return (DWORD)lstrlenA(b);
}

EXPORT DWORD WINAPI GetPrivateProfileSectionNamesA(LPSTR out, DWORD n, LPCSTR file)
{
    return GetPrivateProfileStringA(NULL, NULL, "", out, n, file);
}
