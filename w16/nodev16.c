/* Printing and serial and parallel ports for 16-bit code: GDI's printer
 * functions and spooler, COMMDLG's PrintDlg and USER's communications
 * functions on a machine without a printer and a modem. The answers are
 * those of Windows 98 SE (docs/cleanroom/no-printer.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"

/* ---------------------------------------------------------------- GDI */

static int is_dc(struct w16frame *f, int o)
{
    DWORD t = G(DWORD, GetObjectType, (HGDIOBJ), HG(f, o));
    return t == OBJ_DC || t == OBJ_MEMDC;
}
#define FAILED16 ((u16)SP_ERROR)

u32 SetAbortProc16(struct w16frame *f) { return is_dc(f, 4) ? 1 : FAILED16; }
u32 StartDoc16(struct w16frame *f) { return is_dc(f, 4) ? 1 : FAILED16; }   /* on any DC; the pages fail */
u32 StartPage16(struct w16frame *f) { return is_dc(f, 0) ? FAILED16 : 0; }
u32 PrintFails16(struct w16frame *f) { return FAILED16; }   /* EndPage, EndDoc, AbortDoc */
u32 ResetDC16(struct w16frame *f) { return is_dc(f, 4) ? A(f, 4) : 0; }

/* Escape(hdc, escape, count, input, output): a private escape can
 * supply two far pointers and a zero count. Control has no lengths. The
 * escapes of a print job do not go to the display driver. */
u32 Escape16(struct w16frame *f)
{
    int r;
    if (!is_dc(f, 12))
        return FAILED16;
    switch (A(f, 10)) {
    case NEWFRAME: case ABORTDOC: case ENDDOC:
        return FAILED16;
    case SETABORTPROC: case STARTDOC:
        return 1;
    }
    r = G(int, W98RW_GdiEscape16, (int, u32, u32), A(f, 10), D(f, 4), D(f, 0));
    if (w16_trace)                  /* the code and result, for driver traces */
        w16_log("Escape(%x, count %x, %x, %x) -> %x", A(f, 10), A(f, 8), D(f, 4), D(f, 0), r & 0xFFFF);
    return (u16)r;
}

/* ------------------------------------------------------------ COMMDLG */

/* PRINTDLG16 (Windows 3.1 SDK): lStructSize 0, hwndOwner 4, hDevMode 6,
 * hDevNames 8, hDC 10, Flags 12, ...; 52 bytes. It is left as it is. */
u32 w16_cderr;                      /* what CommDlgExtendedError says after PrintDlg */

u32 PrintDlg16(struct w16frame *f)
{
    const u8 *o = (const u8 *)P(f, 0);
    if (!o || *(const u32 *)o != 52) {
        w16_cderr = 1;                  /* CDERR_STRUCTSIZE */
        return 0;
    }
    PRINTDLGA p;
    memset(&p, 0, sizeof p);
    p.lStructSize = sizeof p;
    p.hwndOwner = (HWND)(u32)*(const u16 *)(o + 4);
    p.Flags = *(const u32 *)(o + 12) & (PD_RETURNDEFAULT | PD_NOWARNING);
    BOOL r = CALL("COMDLG32.DLL", BOOL, PrintDlgA, (LPPRINTDLGA), &p);
    w16_cderr = CALL("COMDLG32.DLL", DWORD, CommDlgExtendedError, (void));
    return (u16)r;
}

u32 CommDlgExtendedError16(struct w16frame *f) { return w16_cderr; }

/* ------------------------------------------- USER: the ports
 * There is no COMM.DRV: a port that the machine has cannot be used, others
 * do not exist, and no identifier is ever open. */
enum { E_BADID = -1, E_NOPEN = -3, E_HARDWARE = -10, E_MODE = 0x8000 };     /* IE_xxx, CE_MODE */

static int bad_id(u16 id) { return (s16)id < 0; }

u32 OpenComm16(struct w16frame *f)
{
    const char *name = P(f, 4);
    char dev[5], to[8];
    if (!name)
        return (u16)E_BADID;
    lstrcpynA(dev, name, sizeof dev);
    if (lstrlenA(dev) != 4 || (name[4] && name[4] != ':'))
        return (u16)E_BADID;
    return (u16)(QueryDosDeviceA(dev, to, sizeof to) ? E_HARDWARE : E_BADID);
}
u32 CommFails16(struct w16frame *f) { return (u16)E_BADID; }    /* CloseComm, WriteComm, UngetCommChar */
u32 SetCommState16(struct w16frame *f) { return (u16)E_NOPEN; }
u32 GetCommState16(struct w16frame *f) { return (u16)(bad_id(A(f, 4)) ? E_BADID : E_NOPEN); }
u32 ReadComm16(struct w16frame *f) { return bad_id(A(f, 6)) ? (u16)E_BADID : 0; }
u32 GetCommError16(struct w16frame *f) { return bad_id(A(f, 4)) ? 0 : E_MODE; }
static u32 closed(u16 id) { return bad_id(id) ? (u16)E_BADID : E_MODE; }
u32 CommClosed16(struct w16frame *f) { return closed(A(f, 0)); }        /* (id): SetCommBreak, ClearCommBreak */
u32 CommClosed16w(struct w16frame *f) { return closed(A(f, 2)); }       /* (id, x): FlushComm, TransmitCommChar */
u32 EscapeCommFunction16(struct w16frame *f)
{
    if (bad_id(A(f, 2)))
        return (u32)E_BADID;
    /* GETMAXCOM, GETMAXLPT: the last identifiers, of COM4 and LPT3 */
    return A(f, 0) == 9 ? 3 : A(f, 0) == 8 ? 0x82 : E_MODE;
}

/* BuildCommDCB(string, DCB16): KERNEL32's, put into the packed 16-bit DCB:
 * Id 0, BaudRate 1, ByteSize 3, Parity 4, StopBits 5, three time-outs,
 * flags 12, ... The fields the string does not give stay. */
u32 BuildCommDCB16(struct w16frame *f)
{
    const char *s = P(f, 4);
    u8 *o = (u8 *)P(f, 0);
    DCB d;
    memset(&d, 0, sizeof d);
    d.DCBlength = sizeof d;
    if (!s || !o || !BuildCommDCBA(s, &d))
        return (u16)-1;
    int lpt = (s[0] | 0x20) == 'l';
    o[0] = (u8)(s[0] && s[1] && s[2] && s[3] >= '1' && s[3] <= '9' ? s[3] - '1' + (lpt ? 0x80 : 0) : 0);
    *(u16 *)(o + 1) = (u16)d.BaudRate;
    o[3] = d.ByteSize;
    o[4] = d.Parity;
    o[5] = d.StopBits;
    u16 fl = *(u16 *)(o + 12) & ~(1 << 3 | 1 << 4 | 1 << 8 | 1 << 9);
    *(u16 *)(o + 12) = (u16)(fl | 1 | d.fOutxCtsFlow << 3 | d.fOutxDsrFlow << 4 | d.fOutX << 8 | d.fInX << 9);
    return 0;
}
