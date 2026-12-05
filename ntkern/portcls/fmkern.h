/* What w32/winmm/fm.c needs when PORTCLS.SYS builds it as the engine of
 * its FM synthesizer miniport (midiports.cpp): port I/O, a delay, the
 * chip's base port, and no environment.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef FMKERN_H
#define FMKERN_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed short s16;

extern u16 fm_base;                     /* 388h, or the miniport's resource */
#define FM fm_base

void fmk_out(u16 port, u8 v);
u8 fmk_in(u16 port);
void fmk_delay(u32 ms);
#define outb fmk_out
#define inb fmk_in
#define delay_ms fmk_delay
#define dbgout(...) ((void)0)          /* midiports.cpp says what it found */
#define env_get(name, buf, n) ((void)(name), (void)(buf), (void)(n), 0)

#ifndef NULL
#define NULL ((void *)0)
#endif
void *memset(void *d, int c, unsigned n);

int fm_probe(void);
int fm_voices(void);
int fm_opl3(void);
void fm_reset(void);
void fm_all_off(void);
void fm_msg(u8 s, u8 d1, u8 d2);
void fm_set_volume(u32 vol);
u32 fm_get_volume(void);

#endif
