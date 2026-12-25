/* Shared by the INT 21h layer of 16-bit code: dos16.c and its long file
 * name functions, lfn16.c.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DOS16_H
#define DOS16_H
#include "w16.h"

#define AX(f) ((u16)(f)->eax)
#define AH(f) ((u8)((f)->eax >> 8))
#define AL(f) ((u8)(f)->eax)
#define BX(f) ((u16)(f)->ebx)
#define BL(f) ((u8)(f)->ebx)
#define CX(f) ((u16)(f)->ecx)
#define DX(f) ((u16)(f)->edx)
#define SET(r, v) ((r) = ((r) & 0xFFFF0000u) | (u16)(v))

/* DPMI 0300h's registers */
struct dos16_rm {
    u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
};
void dos16_regs(struct dos16_rm *r, const struct w16frame *f);  /* the caller's, segments 0 */
int dos16_real(struct dos16_rm *r);             /* INT 21h of real mode; CF */

int dos16_fail(struct w16frame *f, u32 e);      /* AX = the DOS error (0: of the last Win32 call); 1 */
void dos16_code(UINT cp, const char *s, char *d);  /* to the code page cp (CP_OEMCP, CP_ACP) from the other */
void dos16_upper(char *s, u32 n);               /* n ANSI characters, up to MAX_PATH */
int dos16_name(segptr p, char *n);              /* a name of up to MAX_PATH, DOS code page -> ANSI; 0: none */
int dos16_open(struct w16frame *f, const char *name, u16 mode, u32 how, u32 attr);  /* AX = handle; 0 or the error */
u8 dos16_drive(void);                           /* the current one, 0 = A: */
int dos16_chdir(segptr name);
int dos16_curdir(u8 drive, char *p);            /* "X:\\..." of drive (1 = A:, 0 the current one), ANSI, MAX_PATH */
int w16_lfn21(struct w16frame *f);

#endif
