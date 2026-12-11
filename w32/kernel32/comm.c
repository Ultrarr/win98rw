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
 * port. Two forms, never mixed: "96,n,8,1[,x|p]" (all four fields, the
 * two-digit baud short forms of MODE) and "baud=9600 parity=n data=8
 * stop=1 to=on xon=off odsr= octs= dtr= rts= idsr=". Either may start with
 * "COMn:" (any n from 1). Parity sets Parity only, not fParity; a string
 * that does not parse leaves the DCB and the time-outs as they were
 * (DCBlength aside) and fails with ERROR_INVALID_PARAMETER. */
static int word_eq(const char *p, const char *w, int n)
{
    for (int i = 0; i < n; i++)
        if (!p[i] || (p[i] | 0x20) != w[i])
            return 0;
    return 1;
}

static const char *skip_sp(const char *p)
{
    while (*p == ' ')
        p++;
    return p;
}

static const char *parse_num(const char *p, DWORD *v)
{
    if (*p < '0' || *p > '9')
        return NULL;
    DWORD n = 0;
    while (*p >= '0' && *p <= '9')
        n = n * 10 + (DWORD)(*p++ - '0');
    *v = n;
    return p;
}

static const char *parse_parity(const char *p, BYTE *par)
{
    switch (*p | 0x20) {
    case 'n': *par = NOPARITY; break;
    case 'o': *par = ODDPARITY; break;
    case 'e': *par = EVENPARITY; break;
    case 'm': *par = MARKPARITY; break;
    case 's': *par = SPACEPARITY; break;
    default: return NULL;
    }
    return p + 1;
}

static const char *parse_data(const char *p, BYTE *size)
{
    DWORD v;
    if (!(p = parse_num(p, &v)) || v < 5 || v > 8)
        return NULL;
    *size = (BYTE)v;
    return p;
}

static const char *parse_stop(const char *p, BYTE *stop)
{
    DWORD v;
    if (p[0] == '1' && p[1] == '.' && p[2] == '5') {
        *stop = ONE5STOPBITS;
        return p + 3;
    }
    if (!(p = parse_num(p, &v)) || (v != 1 && v != 2))
        return NULL;
    *stop = v == 1 ? ONESTOPBIT : TWOSTOPBITS;
    return p;
}

static const char *parse_onoff(const char *p, DWORD *on)
{
    if (word_eq(p, "on", 2)) {
        *on = 1;
        return p + 2;
    }
    if (word_eq(p, "off", 3)) {
        *on = 0;
        return p + 3;
    }
    return NULL;
}

/* "96,n,8,1[,x|p]" */
static BOOL dcb_old(const char *p, DCB *d)
{
    if (!(p = parse_num(p, &d->BaudRate)))
        return FALSE;
    switch (d->BaudRate) {     /* MODE's short forms */
    case 11: case 30: case 60: d->BaudRate *= 10; break;
    case 12: case 24: case 48: case 96: d->BaudRate *= 100; break;
    case 19: d->BaudRate = 19200; break;
    }
    p = skip_sp(p);
    if (*p++ != ',' || !(p = parse_parity(skip_sp(p), &d->Parity)))
        return FALSE;
    p = skip_sp(p);
    if (*p++ != ',' || !(p = parse_data(skip_sp(p), &d->ByteSize)))
        return FALSE;
    p = skip_sp(p);
    if (*p++ != ',' || !(p = parse_stop(skip_sp(p), &d->StopBits)))
        return FALSE;
    char last = 0;
    p = skip_sp(p);
    if (*p == ',') {
        p = skip_sp(p + 1);
        if (*p)
            last = (char)(*p++ | 0x20);
        p = skip_sp(p);
    }
    if (last && last != 'x' && last != 'p')
        return FALSE;
    /* the flow control follows the last field (none: no handshake) */
    d->fInX = d->fOutX = last == 'x';
    d->fOutxCtsFlow = d->fOutxDsrFlow = last == 'p';
    d->fDtrControl = last == 'p' ? DTR_CONTROL_HANDSHAKE : DTR_CONTROL_ENABLE;
    d->fRtsControl = last == 'p' ? RTS_CONTROL_HANDSHAKE : RTS_CONTROL_ENABLE;
    return !*p;
}

/* "baud=9600 parity=n data=8 stop=1 ..." */
static BOOL dcb_new(const char *p, DCB *d, COMMTIMEOUTS *to)
{
    int baud = 0, stop = 0;
    DWORD on;
    while (*p) {
        p = skip_sp(p);
        if (word_eq(p, "baud=", 5)) {
            baud = 1;
            p = parse_num(p + 5, &d->BaudRate);
        } else if (word_eq(p, "parity=", 7)) {
            p = parse_parity(p + 7, &d->Parity);
        } else if (word_eq(p, "data=", 5)) {
            p = parse_data(p + 5, &d->ByteSize);
        } else if (word_eq(p, "stop=", 5)) {
            stop = 1;
            p = parse_stop(p + 5, &d->StopBits);
        } else if (word_eq(p, "to=", 3)) {
            if ((p = parse_onoff(p + 3, &on))) {
                memset(to, 0, sizeof *to);
                to->WriteTotalTimeoutConstant = on ? 60000 : 0;
            }
        } else if (word_eq(p, "xon=", 4)) {
            if ((p = parse_onoff(p + 4, &on)))
                d->fOutX = d->fInX = on;
        } else if (word_eq(p, "odsr=", 5)) {
            if ((p = parse_onoff(p + 5, &on)))
                d->fOutxDsrFlow = on;
        } else if (word_eq(p, "octs=", 5)) {
            if ((p = parse_onoff(p + 5, &on)))
                d->fOutxCtsFlow = on;
        } else if (word_eq(p, "dtr=", 4)) {
            if ((p = parse_onoff(p + 4, &on)))
                d->fDtrControl = on;
        } else if (word_eq(p, "rts=", 4)) {
            if ((p = parse_onoff(p + 4, &on)))
                d->fRtsControl = on;
        } else if (word_eq(p, "idsr=", 5)) {
            if ((p = parse_onoff(p + 5, &on)))
                d->fDsrSensitivity = on;
        } else {
            return FALSE;
        }
        if (!p || (*p && *p != ' '))
            return FALSE;
    }
    if (!stop)                      /* two stop bits at 110 baud, else one */
        d->StopBits = baud && d->BaudRate == 110 ? TWOSTOPBITS : ONESTOPBIT;
    return TRUE;
}

static BOOL build_dcb(LPCSTR s, LPDCB d, LPCOMMTIMEOUTS to)
{
    if (!s || !d) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    d->DCBlength = sizeof *d;
    DCB nd = *d;
    COMMTIMEOUTS nt;
    if (to)
        nt = *to;
    else
        memset(&nt, 0, sizeof nt);
    const char *p = s;
    BOOL ok = TRUE;
    if (word_eq(p, "com", 3)) {     /* "COMn:" or "COMn " in front */
        p += 3;
        if (*p < '1' || *p > '9')
            ok = FALSE;
        while (*p >= '0' && *p <= '9')
            p++;
        if (*p != ':' && *p != ' ')
            ok = FALSE;
        p = skip_sp(p);
        if (*p == ':')
            p = skip_sp(p + 1);
    } else if (*p == ' ') {
        ok = FALSE;
    }
    if (ok) {
        const char *c = p;
        while (*c && *c != ',')
            c++;
        ok = *c ? dcb_old(p, &nd) : dcb_new(p, &nd, &nt);
    }
    if (!ok) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *d = nd;
    if (to)
        *to = nt;
    return TRUE;
}

EXPORT BOOL WINAPI BuildCommDCBA(LPCSTR s, LPDCB d) { return build_dcb(s, d, NULL); }
EXPORT BOOL WINAPI BuildCommDCBAndTimeoutsA(LPCSTR s, LPDCB d, LPCOMMTIMEOUTS t) { return build_dcb(s, d, t); }
