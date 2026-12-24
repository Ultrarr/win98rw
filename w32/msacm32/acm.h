/* Our MSACM32.DLL: the audio compression manager with built-in drivers
 * (PCM converter, IMA ADPCM, Microsoft ADPCM). A private DLL at 70400000h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ACM_H
#define ACM_H
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <msacm.h>
#include "../lib/mini.h"

typedef signed int s32;
typedef signed char s8;

#define MAX_WFX 64               /* the largest format we keep: MS ADPCM with 7 coefficients is 50 */

union wfx { WAVEFORMATEX w; u8 b[MAX_WFX]; };

struct astream;
struct acmdrv {
    const char *shortname, *longname;
    WORD mid, pid;
    DWORD support;               /* ACMDRIVERDETAILS_SUPPORTF_* */
    const WORD *tags;            /* format tags it knows */
    int ntags;
    /* can it convert src to dst? */
    int (*can)(const WAVEFORMATEX *src, const WAVEFORMATEX *dst);
    /* the destination format it suggests for src (dst->wFormatTag set to
     * what is wanted, or 0), nonzero if it has one */
    int (*suggest)(const WAVEFORMATEX *src, WAVEFORMATEX *dst, DWORD flags);
};

struct astream {
    DWORD magic;
    const struct acmdrv *d;
    union wfx src, dst;
    DWORD flags;                 /* ACM_STREAMOPENF_* */
    DWORD_PTR cb, inst;
    DWORD cbtype;                /* CALLBACK_* */
    /* PCM converter state */
    u32 step, phase;             /* source frames per output frame, 16.16 */
    int primed, have_b;
    s32 a[2], b[2];
};
#define AS_MAGIC 0x31534341u    /* 'ACS1' */

extern const struct acmdrv drv_pcm, drv_ima, drv_msadpcm;
extern const struct acmdrv *const drivers[];
extern const int ndrivers;
/* every driver d, or just `only` if that is not NULL */
#define EACH_DRIVER(d, only)                                                                       \
    for (const struct acmdrv *const *dp_ = drivers, *d; dp_ < drivers + ndrivers && (d = *dp_, 1); dp_++) \
        if (!(only) || d == (only))

/* conversion (codecs.c): consume from src, produce into dst; returns the
 * bytes used and made */
void conv_start(struct astream *s);
void conv_run(struct astream *s, const u8 *src, u32 sn, u8 *dst, u32 dn, DWORD flags, u32 *used, u32 *made);
u32 conv_size(const struct astream *s, u32 n, int from_dst);

/* standard formats of a tag (formats.c) */
int fmt_count(WORD tag);
int fmt_make(WORD tag, int index, WAVEFORMATEX *w);
int fmt_size(WORD tag);
u32 wfx_size(const WAVEFORMATEX *w);
#endif
