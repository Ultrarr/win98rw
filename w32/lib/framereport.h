/* Counting a program's frames and the report C:\FPS.TXT, for DDRAW.DLL and
 * for the stand-in FPSCOUNT on Windows 95 and 98 (docs/directx/framerate.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef FRAMEREPORT_H
#define FRAMEREPORT_H
#include "framerate.h"

/* how an update came to the primary */
enum fps_how { FPS_DRAWN, FPS_BY_DC, FPS_CLEARED };

extern struct framerate fc_rate;
extern int fc_counting;                 /* the program has shown a frame in this mode */

/* write: the report is wanted. The mode is that of the screen. */
void fc_flipped(int w, int h, int bpp, int write);
void fc_updated(int w, int h, int bpp, int write, const RECT *r, enum fps_how how);
void fc_end(void);                      /* full screen, the mode or the program ends */

#endif
