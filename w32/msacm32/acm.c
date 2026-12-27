/* The audio compression manager (ACM) as the Win32 SDK documents it:
 * drivers and their details, format tags and formats, suggestions, and
 * conversion streams. Our drivers are built in (codecs.c); a driver ID
 * (HACMDRIVERID) is one of them, an open driver (HACMDRIVER) a small
 * object pointing at one.
 * Our choices: conversions run at once, inside acmStreamConvert, also for
 * streams opened ACM_STREAMOPENF_ASYNC (which then get MM_ACM_DONE at
 * once); no filters; the format and filter choosers report a cancel;
 * installable ACM drivers (SYSTEM.INI "msacm.xxx") are not loaded.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "acm.h"
#include <stddef.h>

#define AD_MAGIC 0x31444341u    /* 'ACD1' */
struct adrv {
    DWORD magic;
    const struct acmdrv *d;
};

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

#define ACM_VERSION 0x04030000u      /* 4.03, as Windows 98 SE */

static const struct acmdrv *drv_of_id(HACMDRIVERID id)
{
    EACH_DRIVER(d, NULL)
        if ((HACMDRIVERID)d == id)
            return d;
    return NULL;
}

/* an open driver; the ID of one is taken too */
static const struct acmdrv *drv_of(HACMDRIVER h)
{
    struct adrv *a = (struct adrv *)h;
    const struct acmdrv *d = drv_of_id((HACMDRIVERID)h);
    return d ? d : a && a->magic == AD_MAGIC ? a->d : NULL;
}

/* the driver a call is limited to, NULL for none (h 0); 0: h is bad */
static int drv_arg(HACMDRIVER h, const struct acmdrv **only)
{
    *only = h ? drv_of(h) : NULL;
    return !h || *only;
}

static struct astream *stream_of(HACMSTREAM h)
{
    struct astream *s = (struct astream *)h;
    return s && s->magic == AS_MAGIC ? s : NULL;
}

/* the first bytes of a details structure to a caller whose own is that short */
static MMRESULT give(void *out, DWORD size, void *details, DWORD n)
{
    if (size < n)
        *(DWORD *)details = n = size;           /* cbStruct */
    memcpy(out, details, n);
    return 0;
}
/* what the A and W structures have in common: everything before the first string */
#define HEAD(d, s, a, first) memcpy(d, s, offsetof(a, first))

EXPORT DWORD WINAPI acmGetVersion(void) { return ACM_VERSION; }

EXPORT MMRESULT WINAPI acmMetrics(HACMOBJ o, UINT m, LPVOID out)
{
    if (!out)
        return MMSYSERR_INVALPARAM;
    DWORD *d = out;
    switch (m) {
    case ACM_METRIC_COUNT_DRIVERS: case ACM_METRIC_COUNT_LOCAL_DRIVERS:
        *d = (DWORD)ndrivers; return 0;
    case ACM_METRIC_COUNT_CODECS: case ACM_METRIC_COUNT_LOCAL_CODECS:
        *d = (DWORD)ndrivers - 1; return 0;     /* all but the PCM converter */
    case ACM_METRIC_COUNT_CONVERTERS: case ACM_METRIC_COUNT_LOCAL_CONVERTERS:
        *d = 1; return 0;
    case ACM_METRIC_COUNT_FILTERS: case ACM_METRIC_COUNT_LOCAL_FILTERS:
    case ACM_METRIC_COUNT_DISABLED: case ACM_METRIC_COUNT_LOCAL_DISABLED:
    case ACM_METRIC_COUNT_HARDWARE: case ACM_METRIC_MAX_SIZE_FILTER:
        *d = 0; return 0;
    case ACM_METRIC_HARDWARE_WAVE_INPUT: case ACM_METRIC_HARDWARE_WAVE_OUTPUT:
        *d = WAVE_MAPPER; return ACMERR_NOTPOSSIBLE;
    case ACM_METRIC_MAX_SIZE_FORMAT: {
        const struct acmdrv *only = o ? drv_of((HACMDRIVER)o) : NULL;
        int mx = 0;
        EACH_DRIVER(dv, only)
            for (int t = 0; t < dv->ntags; t++)
                mx = imax(mx, fmt_size(dv->tags[t]));
        *d = (DWORD)mx;
        return 0;
    }
    case ACM_METRIC_DRIVER_SUPPORT: {
        const struct acmdrv *dv = drv_of_id((HACMDRIVERID)o);
        if (!dv)
            return MMSYSERR_INVALHANDLE;
        *d = dv->support;
        return 0;
    }
    case ACM_METRIC_DRIVER_PRIORITY:
        *d = 1;
        return 0;
    }
    return MMSYSERR_NOTSUPPORTED;
}

EXPORT MMRESULT WINAPI acmDriverEnum(ACMDRIVERENUMCB cb, DWORD_PTR inst, DWORD flags)
{
    if (!cb)
        return MMSYSERR_INVALPARAM;
    EACH_DRIVER(d, NULL)
        if (!cb((HACMDRIVERID)d, inst, d->support))
            break;
    return 0;
}

EXPORT MMRESULT WINAPI acmDriverID(HACMOBJ o, LPHACMDRIVERID out, DWORD flags)
{
    if (!out)
        return MMSYSERR_INVALPARAM;
    const struct acmdrv *d = drv_of((HACMDRIVER)o);
    struct astream *s = stream_of((HACMSTREAM)o);
    if (!d && !(d = s ? s->d : NULL))
        return MMSYSERR_INVALHANDLE;
    *out = (HACMDRIVERID)d;
    return 0;
}

static void details(const struct acmdrv *d, ACMDRIVERDETAILSA *a)
{
    memset(a, 0, sizeof *a);
    a->cbStruct = sizeof *a;
    a->fccType = ACMDRIVERDETAILS_FCCTYPE_AUDIOCODEC;
    a->wMid = d->mid;
    a->wPid = d->pid;
    a->vdwACM = ACM_VERSION;
    a->vdwDriver = 0x04000000;
    a->fdwSupport = d->support;
    a->cFormatTags = (DWORD)d->ntags;
    strncpy_(a->szShortName, d->shortname, sizeof a->szShortName);
    strncpy_(a->szLongName, d->longname, sizeof a->szLongName);
    strncpy_(a->szCopyright, "win98rw, GPL-2.0-or-later", sizeof a->szCopyright);
}

EXPORT MMRESULT WINAPI acmDriverDetailsA(HACMDRIVERID id, LPACMDRIVERDETAILSA out, DWORD flags)
{
    const struct acmdrv *d = drv_of_id(id);
    if (!d)
        return MMSYSERR_INVALHANDLE;
    if (!out || out->cbStruct < 8 || flags)
        return MMSYSERR_INVALPARAM;
    ACMDRIVERDETAILSA a;
    details(d, &a);
    return give(out, out->cbStruct, &a, sizeof a);
}

EXPORT MMRESULT WINAPI acmDriverDetailsW(HACMDRIVERID id, LPACMDRIVERDETAILSW out, DWORD flags)
{
    const struct acmdrv *d = drv_of_id(id);
    if (!d)
        return MMSYSERR_INVALHANDLE;
    if (!out || out->cbStruct < 8 || flags)
        return MMSYSERR_INVALPARAM;
    ACMDRIVERDETAILSA a;
    ACMDRIVERDETAILSW w;
    details(d, &a);
    memset(&w, 0, sizeof w);
    HEAD(&w, &a, ACMDRIVERDETAILSA, szShortName);
    w.cbStruct = sizeof w;
    wide_ascii(w.szShortName, a.szShortName, ACMDRIVERDETAILS_SHORTNAME_CHARS);
    wide_ascii(w.szLongName, a.szLongName, ACMDRIVERDETAILS_LONGNAME_CHARS);
    wide_ascii(w.szCopyright, a.szCopyright, ACMDRIVERDETAILS_COPYRIGHT_CHARS);
    return give(out, out->cbStruct, &w, sizeof w);
}

EXPORT MMRESULT WINAPI acmDriverOpen(LPHACMDRIVER out, HACMDRIVERID id, DWORD flags)
{
    if (!out)
        return MMSYSERR_INVALPARAM;
    *out = NULL;
    const struct acmdrv *d = drv_of_id(id);
    if (!d)
        return MMSYSERR_INVALHANDLE;
    struct adrv *a = mem_alloc(sizeof *a);
    if (!a)
        return MMSYSERR_NOMEM;
    a->magic = AD_MAGIC;
    a->d = d;
    *out = (HACMDRIVER)a;
    return 0;
}

EXPORT MMRESULT WINAPI acmDriverClose(HACMDRIVER h, DWORD flags)
{
    struct adrv *a = (struct adrv *)h;
    if (!a || a->magic != AD_MAGIC)
        return MMSYSERR_INVALHANDLE;
    a->magic = 0;
    mem_free(a);
    return 0;
}

EXPORT LRESULT WINAPI acmDriverMessage(HACMDRIVER h, UINT m, LPARAM a, LPARAM b)
{
    return drv_of(h) ? MMSYSERR_NOTSUPPORTED : MMSYSERR_INVALHANDLE;
}
EXPORT MMRESULT WINAPI acmDriverAddA(LPHACMDRIVERID out, HINSTANCE h, LPARAM l, DWORD prio, DWORD flags) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI acmDriverAddW(LPHACMDRIVERID out, HINSTANCE h, LPARAM l, DWORD prio, DWORD flags) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI acmDriverRemove(HACMDRIVERID id, DWORD flags) { return drv_of_id(id) ? MMSYSERR_NOTSUPPORTED : MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI acmDriverPriority(HACMDRIVERID id, DWORD prio, DWORD flags) { return 0; }

/* --- format tags ---------------------------------------------------- */

static void tag_details(const struct acmdrv *d, int i, ACMFORMATTAGDETAILSA *t)
{
    WORD tag = d->tags[i];
    DWORD cb = t->cbStruct;
    memset(t, 0, sizeof *t);
    t->cbStruct = cb;
    t->dwFormatTagIndex = (DWORD)i;
    t->dwFormatTag = tag;
    t->cbFormatSize = (DWORD)fmt_size(tag);
    t->fdwSupport = d->support;
    t->cStandardFormats = (DWORD)fmt_count(tag);
    strncpy_(t->szFormatTag, fmt_name(tag), sizeof t->szFormatTag);
}

EXPORT MMRESULT WINAPI acmFormatTagDetailsA(HACMDRIVER h, LPACMFORMATTAGDETAILSA t, DWORD flags)
{
    if (!t || t->cbStruct < sizeof *t)
        return MMSYSERR_INVALPARAM;
    const struct acmdrv *only;
    if (!drv_arg(h, &only))
        return MMSYSERR_INVALHANDLE;
    switch (flags & ACM_FORMATTAGDETAILSF_QUERYMASK) {
    case ACM_FORMATTAGDETAILSF_INDEX:
        if (!only)
            return MMSYSERR_INVALPARAM;
        if (t->dwFormatTagIndex >= (DWORD)only->ntags)
            return ACMERR_NOTPOSSIBLE;
        tag_details(only, (int)t->dwFormatTagIndex, t);
        return 0;
    case ACM_FORMATTAGDETAILSF_FORMATTAG:
    case ACM_FORMATTAGDETAILSF_LARGESTSIZE: {
        /* the first, or the largest, format of the tag (of any tag: unknown) */
        int best = 0, large = (flags & ACM_FORMATTAGDETAILSF_QUERYMASK) == ACM_FORMATTAGDETAILSF_LARGESTSIZE;
        const struct acmdrv *bd = NULL;
        EACH_DRIVER(d, only)
            for (int i = 0; i < d->ntags; i++)
                if ((d->tags[i] == t->dwFormatTag || (large && t->dwFormatTag == WAVE_FORMAT_UNKNOWN)) &&
                    (!bd || fmt_size(d->tags[i]) > fmt_size(bd->tags[best]))) {
                    bd = d;
                    best = i;
                }
        if (!bd)
            return ACMERR_NOTPOSSIBLE;
        tag_details(bd, best, t);
        return 0;
    }
    }
    return MMSYSERR_INVALFLAG;
}

static void tag_wide(ACMFORMATTAGDETAILSW *w, const ACMFORMATTAGDETAILSA *a)
{
    HEAD(w, a, ACMFORMATTAGDETAILSA, szFormatTag);
    w->cbStruct = sizeof *w;
    wide_ascii(w->szFormatTag, a->szFormatTag, ACMFORMATTAGDETAILS_FORMATTAG_CHARS);
}

EXPORT MMRESULT WINAPI acmFormatTagDetailsW(HACMDRIVER h, LPACMFORMATTAGDETAILSW t, DWORD flags)
{
    if (!t || t->cbStruct < sizeof *t)
        return MMSYSERR_INVALPARAM;
    ACMFORMATTAGDETAILSA a;
    HEAD(&a, t, ACMFORMATTAGDETAILSA, szFormatTag);
    a.cbStruct = sizeof a;
    MMRESULT r = acmFormatTagDetailsA(h, &a, flags);
    if (!r)
        tag_wide(t, &a);
    return r;
}

EXPORT MMRESULT WINAPI acmFormatTagEnumA(HACMDRIVER h, LPACMFORMATTAGDETAILSA t, ACMFORMATTAGENUMCBA cb, DWORD_PTR inst, DWORD flags)
{
    if (!t || !cb || t->cbStruct < sizeof *t)
        return MMSYSERR_INVALPARAM;
    const struct acmdrv *only;
    if (!drv_arg(h, &only))
        return MMSYSERR_INVALHANDLE;
    int pcm_done = 0;
    EACH_DRIVER(d, only) {
        for (int i = 0; i < d->ntags; i++) {
            if (!only && d->tags[i] == WAVE_FORMAT_PCM) {   /* PCM once, from all drivers */
                if (pcm_done)
                    continue;
                pcm_done = 1;
            }
            tag_details(d, i, t);
            if (!cb((HACMDRIVERID)d, t, inst, d->support))
                return 0;
        }
    }
    return 0;
}

struct tagw { ACMFORMATTAGENUMCBW cb; DWORD_PTR inst; ACMFORMATTAGDETAILSW *t; };
static BOOL CALLBACK tag_a2w(HACMDRIVERID id, LPACMFORMATTAGDETAILSA a, DWORD_PTR p, DWORD sup)
{
    struct tagw *x = (struct tagw *)p;
    tag_wide(x->t, a);
    return x->cb(id, x->t, x->inst, sup);
}

EXPORT MMRESULT WINAPI acmFormatTagEnumW(HACMDRIVER h, LPACMFORMATTAGDETAILSW t, ACMFORMATTAGENUMCBW cb, DWORD_PTR inst, DWORD flags)
{
    if (!t || !cb || t->cbStruct < sizeof *t)
        return MMSYSERR_INVALPARAM;
    ACMFORMATTAGDETAILSA a;
    memset(&a, 0, sizeof a);
    a.cbStruct = sizeof a;
    struct tagw x = { cb, inst, t };
    return acmFormatTagEnumA(h, &a, tag_a2w, (DWORD_PTR)&x, flags);
}

/* --- formats -------------------------------------------------------- */

static void fmt_text(const WAVEFORMATEX *w, char *s, unsigned n)
{
    unsigned r = w->nSamplesPerSec, k = r / 1000;
    const char *ch = w->nChannels == 1 ? "Mono" : "Stereo";
    if (w->wFormatTag == WAVE_FORMAT_MPEGLAYER3)
        snprintf_(s, n, "%u kBit/s, %u,%03u Hz, %s", w->nAvgBytesPerSec / 125, k, r % 1000, ch);
    else
        snprintf_(s, n, "%u,%03u Hz, %u Bit, %s", k, r % 1000, w->wBitsPerSample, ch);
}

static int tag_of_driver(const struct acmdrv *d, WORD tag)
{
    for (int i = 0; i < d->ntags; i++)
        if (d->tags[i] == tag)
            return 1;
    return 0;
}

EXPORT MMRESULT WINAPI acmFormatDetailsA(HACMDRIVER h, LPACMFORMATDETAILSA f, DWORD flags)
{
    if (!f || f->cbStruct < sizeof *f || !f->pwfx)
        return MMSYSERR_INVALPARAM;
    const struct acmdrv *only;
    if (!drv_arg(h, &only))
        return MMSYSERR_INVALHANDLE;
    WORD tag = (WORD)f->dwFormatTag;
    if (only && !tag_of_driver(only, tag))
        return ACMERR_NOTPOSSIBLE;
    switch (flags & ACM_FORMATDETAILSF_QUERYMASK) {
    case ACM_FORMATDETAILSF_INDEX: {
        union wfx t;
        if (!fmt_make(tag, (int)f->dwFormatIndex, &t.w))
            return ACMERR_NOTPOSSIBLE;
        u32 n = wfx_size(&t.w);
        if (f->cbwfx < n)
            return MMSYSERR_INVALPARAM;
        memcpy(f->pwfx, &t, n);
        break;
    }
    case ACM_FORMATDETAILSF_FORMAT:
        if (f->pwfx->wFormatTag != tag || !fmt_count(tag))
            return ACMERR_NOTPOSSIBLE;
        break;
    default:
        return MMSYSERR_INVALFLAG;
    }
    f->fdwSupport = only ? only->support : ACMDRIVERDETAILS_SUPPORTF_CODEC | ACMDRIVERDETAILS_SUPPORTF_CONVERTER;
    fmt_text(f->pwfx, f->szFormat, sizeof f->szFormat);
    return 0;
}

static void fmt_wide(ACMFORMATDETAILSW *w, const ACMFORMATDETAILSA *a)
{
    HEAD(w, a, ACMFORMATDETAILSA, szFormat);
    w->cbStruct = sizeof *w;
    wide_ascii(w->szFormat, a->szFormat, ACMFORMATDETAILS_FORMAT_CHARS);
}

EXPORT MMRESULT WINAPI acmFormatDetailsW(HACMDRIVER h, LPACMFORMATDETAILSW f, DWORD flags)
{
    if (!f || f->cbStruct < sizeof *f)
        return MMSYSERR_INVALPARAM;
    ACMFORMATDETAILSA a;
    HEAD(&a, f, ACMFORMATDETAILSA, szFormat);
    a.cbStruct = sizeof a;
    MMRESULT r = acmFormatDetailsA(h, &a, flags);
    if (!r)
        fmt_wide(f, &a);
    return r;
}

/* a standard format passes the enumeration's filter: the fields the
 * flags name must match the template in f->pwfx */
static int passes(const WAVEFORMATEX *w, const WAVEFORMATEX *t, DWORD flags)
{
    if (flags & ACM_FORMATENUMF_WFORMATTAG && w->wFormatTag != t->wFormatTag) return 0;
    if (flags & ACM_FORMATENUMF_NCHANNELS && w->nChannels != t->nChannels) return 0;
    if (flags & ACM_FORMATENUMF_NSAMPLESPERSEC && w->nSamplesPerSec != t->nSamplesPerSec) return 0;
    if (flags & ACM_FORMATENUMF_WBITSPERSAMPLE && w->wBitsPerSample != t->wBitsPerSample) return 0;
    return 1;
}

EXPORT MMRESULT WINAPI acmFormatEnumA(HACMDRIVER h, LPACMFORMATDETAILSA f, ACMFORMATENUMCBA cb, DWORD_PTR inst, DWORD flags)
{
    if (!f || !cb || f->cbStruct < sizeof *f || !f->pwfx)
        return MMSYSERR_INVALPARAM;
    const struct acmdrv *only;
    if (!drv_arg(h, &only))
        return MMSYSERR_INVALHANDLE;
    union wfx tpl, t;
    memcpy(&tpl, f->pwfx, f->cbwfx < MAX_WFX ? f->cbwfx : MAX_WFX);
    int pcm_done = 0;
    EACH_DRIVER(d, only) {
        for (int ti = 0; ti < d->ntags; ti++) {
            WORD tag = d->tags[ti];
            if (!only && tag == WAVE_FORMAT_PCM && !(flags & (ACM_FORMATENUMF_CONVERT | ACM_FORMATENUMF_SUGGEST))) {
                if (pcm_done)
                    continue;
                pcm_done = 1;
            }
            for (int i = 0; fmt_make(tag, i, &t.w); i++) {
                if (!passes(&t.w, &tpl.w, flags))
                    continue;
                if (flags & (ACM_FORMATENUMF_CONVERT | ACM_FORMATENUMF_SUGGEST) &&
                    !d->can(&tpl.w, &t.w) && !d->can(&t.w, &tpl.w))
                    continue;
                u32 n = wfx_size(&t.w);
                if (f->cbwfx < n)
                    continue;
                memcpy(f->pwfx, &t, n);
                f->dwFormatIndex = (DWORD)i;
                f->dwFormatTag = tag;
                f->fdwSupport = d->support;
                fmt_text(&t.w, f->szFormat, sizeof f->szFormat);
                if (!cb((HACMDRIVERID)d, f, inst, d->support))
                    return 0;
            }
        }
    }
    return 0;
}

struct fmtw { ACMFORMATENUMCBW cb; DWORD_PTR inst; ACMFORMATDETAILSW *f; };
static BOOL CALLBACK fmt_a2w(HACMDRIVERID id, LPACMFORMATDETAILSA a, DWORD_PTR p, DWORD sup)
{
    struct fmtw *x = (struct fmtw *)p;
    fmt_wide(x->f, a);
    return x->cb(id, x->f, x->inst, sup);
}

EXPORT MMRESULT WINAPI acmFormatEnumW(HACMDRIVER h, LPACMFORMATDETAILSW f, ACMFORMATENUMCBW cb, DWORD_PTR inst, DWORD flags)
{
    if (!f || !cb || f->cbStruct < sizeof *f)
        return MMSYSERR_INVALPARAM;
    ACMFORMATDETAILSA a;
    HEAD(&a, f, ACMFORMATDETAILSA, szFormat);
    a.cbStruct = sizeof a;
    struct fmtw x = { cb, inst, f };
    return acmFormatEnumA(h, &a, fmt_a2w, (DWORD_PTR)&x, flags);
}

EXPORT MMRESULT WINAPI acmFormatSuggest(HACMDRIVER h, LPWAVEFORMATEX src, LPWAVEFORMATEX dst, DWORD n, DWORD flags)
{
    if (!src || !dst || n < sizeof(PCMWAVEFORMAT))
        return MMSYSERR_INVALPARAM;
    const struct acmdrv *only;
    if (!drv_arg(h, &only))
        return MMSYSERR_INVALHANDLE;
    EACH_DRIVER(d, only) {
        union wfx t;
        memcpy(&t, dst, n < MAX_WFX ? n : MAX_WFX);
        if (d->suggest(src, &t.w, flags)) {
            u32 sz = wfx_size(&t.w);
            if (n < sz)
                return MMSYSERR_INVALPARAM;
            memcpy(dst, &t, sz);
            return 0;
        }
    }
    /* as SE: no driver for the tag, or one that cannot do it */
    EACH_DRIVER(d, only)
        if (tag_of_driver(d, src->wFormatTag))
            return ACMERR_NOTPOSSIBLE;
    return MMSYSERR_NODRIVER;
}

EXPORT MMRESULT WINAPI acmFormatChooseA(LPACMFORMATCHOOSEA c) { return ACMERR_CANCELED; }
EXPORT MMRESULT WINAPI acmFormatChooseW(LPACMFORMATCHOOSEW c) { return ACMERR_CANCELED; }
EXPORT MMRESULT WINAPI acmFilterChooseA(LPACMFILTERCHOOSEA c) { return ACMERR_CANCELED; }
EXPORT MMRESULT WINAPI acmFilterChooseW(LPACMFILTERCHOOSEW c) { return ACMERR_CANCELED; }
EXPORT MMRESULT WINAPI acmFilterDetailsA(HACMDRIVER h, LPACMFILTERDETAILSA f, DWORD fl) { return ACMERR_NOTPOSSIBLE; }
EXPORT MMRESULT WINAPI acmFilterDetailsW(HACMDRIVER h, LPACMFILTERDETAILSW f, DWORD fl) { return ACMERR_NOTPOSSIBLE; }
EXPORT MMRESULT WINAPI acmFilterEnumA(HACMDRIVER h, LPACMFILTERDETAILSA f, ACMFILTERENUMCBA cb, DWORD_PTR i, DWORD fl) { return 0; }
EXPORT MMRESULT WINAPI acmFilterEnumW(HACMDRIVER h, LPACMFILTERDETAILSW f, ACMFILTERENUMCBW cb, DWORD_PTR i, DWORD fl) { return 0; }
EXPORT MMRESULT WINAPI acmFilterTagDetailsA(HACMDRIVER h, LPACMFILTERTAGDETAILSA f, DWORD fl) { return ACMERR_NOTPOSSIBLE; }
EXPORT MMRESULT WINAPI acmFilterTagDetailsW(HACMDRIVER h, LPACMFILTERTAGDETAILSW f, DWORD fl) { return ACMERR_NOTPOSSIBLE; }
EXPORT MMRESULT WINAPI acmFilterTagEnumA(HACMDRIVER h, LPACMFILTERTAGDETAILSA f, ACMFILTERTAGENUMCBA cb, DWORD_PTR i, DWORD fl) { return 0; }
EXPORT MMRESULT WINAPI acmFilterTagEnumW(HACMDRIVER h, LPACMFILTERTAGDETAILSW f, ACMFILTERTAGENUMCBW cb, DWORD_PTR i, DWORD fl) { return 0; }

/* --- streams -------------------------------------------------------- */

static void notify(struct astream *s, UINT msg, LPARAM p)
{
    if (!(s->flags & ACM_STREAMOPENF_ASYNC) || !s->cb)
        return;
    switch (s->cbtype) {
    case CALLBACK_FUNCTION:
        ((void (CALLBACK *)(HACMSTREAM, UINT, DWORD_PTR, LPARAM, LPARAM))s->cb)((HACMSTREAM)s, msg, s->inst, p, 0);
        break;
    case CALLBACK_WINDOW:
        PostMessageA((HWND)s->cb, msg, (WPARAM)s, p);
        break;
    case CALLBACK_EVENT:
        SetEvent((HANDLE)s->cb);
        break;
    }
}

EXPORT MMRESULT WINAPI acmStreamOpen(LPHACMSTREAM out, HACMDRIVER h, LPWAVEFORMATEX src, LPWAVEFORMATEX dst,
                                     LPWAVEFILTER filter, DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    if (out)
        *out = NULL;
    if (!src || !dst || (!out && !(flags & ACM_STREAMOPENF_QUERY)))
        return MMSYSERR_INVALPARAM;
    if (filter)
        return ACMERR_NOTPOSSIBLE;
    if (wfx_size(src) > MAX_WFX || wfx_size(dst) > MAX_WFX)
        return ACMERR_NOTPOSSIBLE;
    const struct acmdrv *only, *d = NULL;
    if (!drv_arg(h, &only))
        return MMSYSERR_INVALHANDLE;
    EACH_DRIVER(k, only)
        if (!d && k->can(src, dst))
            d = k;
    if (!d)
        return ACMERR_NOTPOSSIBLE;
    if (flags & ACM_STREAMOPENF_QUERY)
        return 0;
    struct astream *s = mem_alloc(sizeof *s + d->state);
    if (!s)
        return MMSYSERR_NOMEM;
    s->magic = AS_MAGIC;
    s->d = d;
    memcpy(&s->src, src, wfx_size(src));
    memcpy(&s->dst, dst, wfx_size(dst));
    s->flags = flags;
    s->cb = cb;
    s->inst = inst;
    s->cbtype = flags & CALLBACK_TYPEMASK;
    conv_start(s);
    *out = (HACMSTREAM)s;
    notify(s, MM_ACM_OPEN, 0);
    return 0;
}

EXPORT MMRESULT WINAPI acmStreamClose(HACMSTREAM h, DWORD flags)
{
    struct astream *s = stream_of(h);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    notify(s, MM_ACM_CLOSE, 0);
    s->magic = 0;
    mem_free(s);
    return 0;
}

EXPORT MMRESULT WINAPI acmStreamSize(HACMSTREAM h, DWORD n, LPDWORD out, DWORD flags)
{
    struct astream *s = stream_of(h);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    if (!out)
        return MMSYSERR_INVALPARAM;
    *out = conv_size(s, n, (flags & ACM_STREAMSIZEF_QUERYMASK) == ACM_STREAMSIZEF_DESTINATION);
    return *out ? 0 : ACMERR_NOTPOSSIBLE;
}

EXPORT MMRESULT WINAPI acmStreamReset(HACMSTREAM h, DWORD flags)
{
    return stream_of(h) ? 0 : MMSYSERR_INVALHANDLE;
}

EXPORT MMRESULT WINAPI acmStreamPrepareHeader(HACMSTREAM h, LPACMSTREAMHEADER a, DWORD flags)
{
    if (!stream_of(h))
        return MMSYSERR_INVALHANDLE;
    if (!a || a->cbStruct < sizeof *a || !a->pbSrc || !a->pbDst)
        return MMSYSERR_INVALPARAM;
    a->fdwStatus = (a->fdwStatus & ~ACMSTREAMHEADER_STATUSF_DONE) | ACMSTREAMHEADER_STATUSF_PREPARED;
    a->dwReservedDriver[0] = a->cbSrcLength;    /* the prepared lengths */
    a->dwReservedDriver[1] = a->cbDstLength;
    return 0;
}

EXPORT MMRESULT WINAPI acmStreamUnprepareHeader(HACMSTREAM h, LPACMSTREAMHEADER a, DWORD flags)
{
    if (!stream_of(h))
        return MMSYSERR_INVALHANDLE;
    if (!a || a->cbStruct < sizeof *a)
        return MMSYSERR_INVALPARAM;
    if (!(a->fdwStatus & ACMSTREAMHEADER_STATUSF_PREPARED))
        return ACMERR_UNPREPARED;
    a->fdwStatus &= ~ACMSTREAMHEADER_STATUSF_PREPARED;
    return 0;
}

EXPORT MMRESULT WINAPI acmStreamConvert(HACMSTREAM h, LPACMSTREAMHEADER a, DWORD flags)
{
    struct astream *s = stream_of(h);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    if (!a || a->cbStruct < sizeof *a)
        return MMSYSERR_INVALPARAM;
    if (!(a->fdwStatus & ACMSTREAMHEADER_STATUSF_PREPARED))
        return ACMERR_UNPREPARED;
    if (a->cbSrcLength > a->dwReservedDriver[0] || a->cbDstLength > a->dwReservedDriver[1])
        return MMSYSERR_INVALPARAM;
    if (flags & ACM_STREAMCONVERTF_START)
        conv_start(s);
    a->fdwStatus &= ~ACMSTREAMHEADER_STATUSF_DONE;
    u32 used, made;
    conv_run(s, a->pbSrc, a->cbSrcLength, a->pbDst, a->cbDstLength, flags, &used, &made);
    a->cbSrcLengthUsed = used;
    a->cbDstLengthUsed = made;
    a->fdwStatus |= ACMSTREAMHEADER_STATUSF_DONE;
    notify(s, MM_ACM_DONE, (LPARAM)a);
    return 0;
}

EXPORT MMRESULT WINAPI acmStreamMessage(HACMSTREAM h, UINT m, LPARAM a, LPARAM b)
{
    return stream_of(h) ? MMSYSERR_NOTSUPPORTED : MMSYSERR_INVALHANDLE;
}
