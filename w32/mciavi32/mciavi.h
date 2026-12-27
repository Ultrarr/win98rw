/* Our MCIAVI32.DLL: the MCI "avivideo" driver. A private DLL at 70600000h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MCIAVI_H
#define MCIAVI_H
#include <windows.h>
#include <mmsystem.h>
#include <mmddk.h>
#include <digitalv.h>
#include <mciavi.h>
#include <vfw.h>
#include <mmreg.h>
#include <msacm.h>
#include "../lib/mini.h"
#include "../lib/openmedia.h"

static inline LONG iabs_(LONG v) { return v < 0 ? -v : v; }
#define NBUF 4                          /* sound buffers queued at a time */

struct avi {
    MCIDEVICEID id;
    CRITICAL_SECTION cs;                /* the picture: DrawDib, the frame buffer */
    WCHAR file[MAX_PATH];
    PAVIFILE f;
    PAVISTREAM vs, as;                  /* vs NULL: a file of sound, its samples the frames */
    BITMAPINFOHEADER *vfmt;             /* with the palette */
    LONG frames, first;                 /* video frames, the stream's first */
    DWORD rate, scale;                  /* video frames a second = rate / scale */
    u8 *fbuf;                           /* one compressed frame */
    LONG fbuf_size;
    HDRAWDIB dd;
    LONG decoded;                       /* the frame DrawDib holds, -1 none */
    LONG pos;                           /* the current frame */
    HWND stage, user, full;             /* our window, the program's, full screen */
    RECT src, dst;                      /* MCI rectangles: right and bottom are width and height */
    DWORD timefmt;
    int audio_on, video_on;
    DWORD volume;                       /* 0-1000 */
    /* playing */
    volatile DWORD mode;                /* MCI_MODE_STOP, _PLAY, _PAUSE */
    volatile int stop;                  /* asks the player to stop */
    HANDLE thread, wake;                /* the play loop's; set for it to look at mode and stop */
    LONG from, to;
    DWORD flags;                        /* of the play */
    HWND notify;                        /* a notification is owed to it */
    int owed;
    DWORD skipped;                      /* frames not drawn in the last play */
};

/* play.c */
void stage_create(struct avi *a, DWORD style, HWND parent);
HWND out_window(struct avi *a);
void show_frame(struct avi *a, LONG k, int draw);
void paint(struct avi *a, HWND w, HDC dc);
DWORD play_run(struct avi *a);          /* the play loop; returns the notification */
DWORD WINAPI play_thread(LPVOID p);
void play_stop(struct avi *a);
void play_wake(struct avi *a);
LONG ms_to_frame(struct avi *a, u32 ms);
u32 frame_to_ms(struct avi *a, LONG k);
struct mci_string;
MCIERROR mciavi_string(MCIDEVICEID id, struct mci_string *s);    /* string.c */
#endif
