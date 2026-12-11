/* KERNEL32.DLL for win98rw: serial ports. There is no VCOMM, so no handle
 * is ever a COM port; only the strings of MODE are understood.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

/* Serial ports: there is no VCOMM, so no handle is ever a COM port and
 * these fail as Windows does for a handle that is not one. Programs import
 * them for null-modem play (Diablo's STANDARD.SNP) and go on without. */
static BOOL not_comm(void)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}
EXPORT BOOL WINAPI GetCommState(HANDLE h, LPDCB d) { (void)h; (void)d; return not_comm(); }
EXPORT BOOL WINAPI SetCommState(HANDLE h, LPDCB d) { (void)h; (void)d; return not_comm(); }
EXPORT BOOL WINAPI GetCommTimeouts(HANDLE h, LPCOMMTIMEOUTS t) { (void)h; (void)t; return not_comm(); }
EXPORT BOOL WINAPI SetCommTimeouts(HANDLE h, LPCOMMTIMEOUTS t) { (void)h; (void)t; return not_comm(); }
EXPORT BOOL WINAPI SetupComm(HANDLE h, DWORD in, DWORD out) { (void)h; (void)in; (void)out; return not_comm(); }
EXPORT BOOL WINAPI PurgeComm(HANDLE h, DWORD f) { (void)h; (void)f; return not_comm(); }
EXPORT BOOL WINAPI EscapeCommFunction(HANDLE h, DWORD f) { (void)h; (void)f; return not_comm(); }
EXPORT BOOL WINAPI ClearCommError(HANDLE h, LPDWORD e, LPCOMSTAT st) { (void)h; (void)e; (void)st; return not_comm(); }
EXPORT BOOL WINAPI SetCommMask(HANDLE h, DWORD m) { (void)h; (void)m; return not_comm(); }
EXPORT BOOL WINAPI GetCommMask(HANDLE h, LPDWORD m) { (void)h; (void)m; return not_comm(); }
EXPORT BOOL WINAPI WaitCommEvent(HANDLE h, LPDWORD m, LPOVERLAPPED o) { (void)h; (void)m; (void)o; return not_comm(); }
EXPORT BOOL WINAPI GetCommModemStatus(HANDLE h, LPDWORD m) { (void)h; (void)m; return not_comm(); }
EXPORT BOOL WINAPI TransmitCommChar(HANDLE h, char c) { (void)h; (void)c; return not_comm(); }
EXPORT BOOL WINAPI SetCommBreak(HANDLE h) { (void)h; return not_comm(); }
EXPORT BOOL WINAPI ClearCommBreak(HANDLE h) { (void)h; return not_comm(); }
EXPORT BOOL WINAPI GetCommProperties(HANDLE h, LPCOMMPROP p) { (void)h; (void)p; return not_comm(); }
EXPORT BOOL WINAPI GetCommConfig(HANDLE h, LPCOMMCONFIG c, LPDWORD n) { (void)h; (void)c; (void)n; return not_comm(); }
EXPORT BOOL WINAPI SetCommConfig(HANDLE h, LPCOMMCONFIG c, DWORD n) { (void)h; (void)c; (void)n; return not_comm(); }
/* the same by the port's name: there is no such device */
static BOOL no_port(void)
{
    SetLastError(ERROR_FILE_NOT_FOUND);
    return FALSE;
}
EXPORT BOOL WINAPI GetDefaultCommConfigA(LPCSTR n, LPCOMMCONFIG c, LPDWORD s) { (void)n; (void)c; (void)s; return no_port(); }
EXPORT BOOL WINAPI SetDefaultCommConfigA(LPCSTR n, LPCOMMCONFIG c, DWORD s) { (void)n; (void)c; (void)s; return no_port(); }
EXPORT BOOL WINAPI CommConfigDialogA(LPCSTR n, HWND w, LPCOMMCONFIG c) { (void)n; (void)w; (void)c; return no_port(); }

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
