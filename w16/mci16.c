/* The Media Control Interface of the built-in Win16 MMSYSTEM:
 * mciSendCommand and its neighbours on top of our WINMM. Most of the
 * parameter blocks are the same in both worlds; those with windows,
 * rectangles, strings or 16-bit fields are made into the 32-bit ones and
 * the answers copied back. Layouts: the Windows 3.1 SDK's MMSYSTEM.H and
 * DIGITALV.H. Specification: docs/cleanroom/win16-thunks.md, section 7.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"
#include <mmsystem.h>
#include <digitalv.h>

/* a string in a parameter block, or the number it has instead */
static LPSTR str_or_id(u32 p, int id) { return id ? (LPSTR)p : (LPSTR)w16_lin(p); }

static MCIERROR mci_send(u32 id, UINT msg, u32 fl, void *p)
{
    int l = w16_lock_drop();            /* the device's window and "wait" need the other threads */
    MCIERROR r = M(MCIERROR, mciSendCommandA, (MCIDEVICEID, UINT, DWORD, DWORD_PTR), id, msg, fl, (DWORD_PTR)p);
    w16_lock_take(l);
    return r;
}

/* mciSendCommand(device, message, flags, parameters) */
u32 mciSendCommand16(struct w16frame *f)
{
    u32 id = A(f, 10) == 0xFFFF ? (u32)MCI_ALL_DEVICE_ID : A(f, 10);
    UINT msg = A(f, 8);
    u32 fl = D(f, 4);
    u8 *o = (u8 *)P(f, 0);
    u32 *d = (u32 *)o;
    u16 *w = (u16 *)o;
    u32 p[16];                          /* the 32-bit block; [0] is dwCallback, a window */
    MCIERROR r;
    if (!o)
        return mci_send(id, msg, fl, NULL);
    memset(p, 0, sizeof p);
    if (fl & MCI_NOTIFY)
        p[0] = w[0];
    switch (msg) {
    case MCI_OPEN: {
        MCI_DGV_OPEN_PARMSA *q = (MCI_DGV_OPEN_PARMSA *)p;
        if (fl & MCI_OPEN_TYPE)
            q->lpstrDeviceType = str_or_id(d[2], (fl & MCI_OPEN_TYPE_ID) != 0);
        if (fl & MCI_OPEN_ELEMENT)
            q->lpstrElementName = str_or_id(d[3], (fl & MCI_OPEN_ELEMENT_ID) != 0);
        if (fl & MCI_OPEN_ALIAS)
            q->lpstrAlias = str_or_id(d[4], 0);
        if (fl & (MCI_DGV_OPEN_WS | MCI_DGV_OPEN_PARENT))
            q->dwStyle = d[5];          /* waveaudio: the seconds of its buffer */
        if (fl & MCI_DGV_OPEN_PARENT)
            q->hWndParent = (HWND)(u32)w[12];
        r = mci_send(id, msg, fl, p);
        w[2] = (u16)q->wDeviceID;
        break;
    }
    case MCI_WINDOW: {
        MCI_DGV_WINDOW_PARMSA *q = (MCI_DGV_WINDOW_PARMSA *)p;
        if (fl & MCI_DGV_WINDOW_HWND)
            q->hWnd = (HWND)(u32)w[2];
        q->nCmdShow = w[4];
        if (fl & MCI_DGV_WINDOW_TEXT)
            q->lpstrText = str_or_id(d[3], 0);
        r = mci_send(id, msg, fl, p);
        break;
    }
    case MCI_PUT: case MCI_WHERE: case MCI_UPDATE: case MCI_FREEZE: case MCI_UNFREEZE: {
        MCI_DGV_UPDATE_PARMS *q = (MCI_DGV_UPDATE_PARMS *)p;    /* the others' block with a DC after it */
        if (fl & MCI_DGV_RECT)
            rect_from16(o + 4, &q->rc);
        if (msg == MCI_UPDATE && (fl & MCI_DGV_UPDATE_HDC))
            q->hDC = (HDC)h32(w[6]);
        r = mci_send(id, msg, fl, p);
        if (msg == MCI_WHERE)
            rect_to16(&q->rc, o + 4);
        break;
    }
    case MCI_BREAK: {
        MCI_BREAK_PARMS *q = (MCI_BREAK_PARMS *)p;
        q->nVirtKey = (s16)w[2];
        q->hwndBreak = (HWND)(u32)w[4];
        r = mci_send(id, msg, fl, p);
        break;
    }
    case MCI_INFO: case MCI_SYSINFO:
        p[1] = (u32)w16_lin(d[1]);      /* the buffer, its size */
        p[2] = d[2];
        if (msg == MCI_SYSINFO) {
            p[3] = d[3];
            p[4] = w[8];
        }
        r = mci_send(id, msg, fl, p);
        break;
    case MCI_SAVE: case MCI_LOAD: case MCI_ESCAPE:
        p[1] = (u32)w16_lin(d[1]);
        r = mci_send(id, msg, fl, p);
        break;
    case MCI_STATUS: case MCI_GETDEVCAPS:   /* the answer, what is asked, the track */
        p[2] = d[2];
        if (msg == MCI_STATUS && (fl & MCI_TRACK))
            p[3] = d[3];
        r = mci_send(id, msg, fl, p);
        d[1] = p[1];
        break;
    case MCI_PLAY: case MCI_RECORD: case MCI_SET:
        memcpy(p + 1, d + 1, 8);        /* from and to; the time format and the channel */
        if (msg == MCI_SET && (fl & 0x00FF0000u))
            memcpy(p + 3, d + 3, 24);   /* the device's own: formats, speed */
        r = mci_send(id, msg, fl, p);
        break;
    case MCI_SEEK: case MCI_STEP: case MCI_CUE:
        p[1] = d[1];
        r = mci_send(id, msg, fl, p);
        break;
    default:                            /* only the window to tell */
        r = mci_send(id, msg, fl, p);
    }
    if (w16_trace)
        w16_log("mciSendCommand(%x, %x, %x) -> %x", id, msg, fl, r);
    return r;
}

u32 mciGetDeviceID16(struct w16frame *f)        /* (name) */
{
    return (u16)M(MCIDEVICEID, mciGetDeviceIDA, (LPCSTR), P(f, 0));
}

u32 mciExecute16(struct w16frame *f)            /* (command) */
{
    int l = w16_lock_drop();
    u32 r = (u16)M(BOOL, mciExecute, (LPCSTR), P(f, 0));
    w16_lock_take(l);
    return r;
}
