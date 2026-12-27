/* Our MSACM32.DLL: the audio compression manager with built-in drivers
 * (PCM converter, IMA ADPCM, Microsoft ADPCM, G.711, MPEG audio Layer III).
 * A private DLL at 70400000h.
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
    u32 state;                   /* bytes a stream has for it after struct astream */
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

extern const struct acmdrv drv_pcm, drv_ima, drv_msadpcm, drv_g711, drv_mp3;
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

/* for the drivers that decode to PCM of the source's rate and channels:
 * the test and the suggestion once the source is known to be good */
int decodes_to(const WAVEFORMATEX *src, const WAVEFORMATEX *dst);
int decoder_suggest(const WAVEFORMATEX *src, WAVEFORMATEX *dst, DWORD flags);

/* MPEG audio Layer III (mp3.c) */
void mp3_start(struct astream *s);
void mp3_run(struct astream *s, const u8 *src, u32 sn, u8 *dst, u32 dn, u32 *used, u32 *made);
u32 mp3_size(const struct astream *s, u32 n, int from_dst);
#define MP3_FORMATS 8
void mp3_fill(WAVEFORMATEX *w, int i);

/* standard formats of a tag */
int fmt_count(WORD tag);
int fmt_make(WORD tag, int index, WAVEFORMATEX *w);
int fmt_size(WORD tag);
const char *fmt_name(WORD tag);
u32 wfx_size(const WAVEFORMATEX *w);
#endif
