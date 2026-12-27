/* AMSTREAM.DLL for win98rw: the sound of a multimedia stream as samples
 * the program takes and plays itself, through DirectSound mostly:
 * IAudioMediaStream (the primary audio stream), IAudioData
 * (CLSID_AMAudioData, a buffer and its format) and IAudioStreamSample,
 * whose Update fills that buffer with the next piece of the sound.
 *
 * The sound comes from AVIFIL32, decoded to PCM by MSACM32 if it is not
 * PCM. A format set before the file is open is what the samples get, and
 * MSACM32 converts to it; afterwards only the format there is can be set.
 * As in Windows 98 SE samples are not held back until their time: an
 * Update gives the next piece as soon as it is read, a program that wants
 * the pace of the sound card waits for that. An Update is done when it
 * returns, also with an event or SSUPDATE_ASYNC, for which it says
 * MS_S_PENDING as SE does; SSUPDATE_CONTINUOUS fills the sample once (our
 * choice).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ams.h"

/* ---------------------------------------------------------- the source */

static void step_close(struct convert *c)
{
    if (c->acm) {
        c->h.cbSrcLength = c->size;
        acmStreamUnprepareHeader(c->acm, &c->h, 0);
        acmStreamClose(c->acm, 0);
    }
    mem_free(c->h.pbSrc);
    mem_free(c->h.pbDst);
    memset(c, 0, sizeof *c);
}

/* a conversion of up to size bytes at a time */
static int step_open(struct convert *c, const WAVEFORMATEX *from, const WAVEFORMATEX *to, u32 size)
{
    DWORD out;
    if (acmStreamOpen(&c->acm, NULL, (WAVEFORMATEX *)from, (WAVEFORMATEX *)to, NULL, 0, 0, ACM_STREAMOPENF_NONREALTIME)) {
        c->acm = NULL;
        return 0;
    }
    if (acmStreamSize(c->acm, size, &out, ACM_STREAMSIZEF_SOURCE))
        return 0;
    c->size = size;
    c->h.cbStruct = sizeof c->h;
    c->h.pbSrc = mem_alloc_raw(size);
    c->h.cbSrcLength = size;
    c->h.pbDst = mem_alloc_raw(out);
    c->h.cbDstLength = out;
    return c->h.pbSrc && c->h.pbDst && !acmStreamPrepareHeader(c->acm, &c->h, 0);
}

void sound_close(struct sound *a)
{
    step_close(&a->step[0]);
    step_close(&a->step[1]);
    if (a->as)
        AVIStreamRelease(a->as);
    a->as = NULL;
}

static int same_format(const WAVEFORMATEX *a, const WAVEFORMATEX *b) { return !memcmp(a, b, sizeof(PCMWAVEFORMAT)); }

/* the conversions from the format f of the file's stream to a->fmt (the
 * file's own PCM if that is not set), an eighth of a second at a time */
static int prepare(struct sound *a, const WAVEFORMATEX *f)
{
    AVISTREAMINFOA si;
    if (AVIStreamInfoA(a->as, &si, sizeof si) || !si.dwRate || !si.dwScale)
        return 0;
    a->unit = si.dwSampleSize;
    u32 size = f->nAvgBytesPerSec / 8;
    size = a->unit ? (u32)imax((int)(size / a->unit), 1) * a->unit : (u32)imax((int)si.dwSuggestedBufferSize, (int)size);
    WAVEFORMATEX pcm = *f;
    pcm.cbSize = 0;
    if (f->wFormatTag != WAVE_FORMAT_PCM) {
        pcm.wFormatTag = WAVE_FORMAT_PCM;
        if (acmFormatSuggest(NULL, (WAVEFORMATEX *)f, &pcm, sizeof pcm, ACM_FORMATSUGGESTF_WFORMATTAG) || !step_open(&a->step[0], f, &pcm, size))
            return 0;
    }
    if (!a->fmt.wFormatTag)
        a->fmt = pcm;
    return same_format(&a->fmt, &pcm) || step_open(&a->step[1], &pcm, &a->fmt, pcm.nAvgBytesPerSec / 8 / pcm.nBlockAlign * pcm.nBlockAlign);
}

int sound_open(struct mms *m)
{
    struct sound *a = &m->a;
    LONG n = 0;
    if (AVIFileGetStream(m->file, &a->as, streamtypeAUDIO, 0)) {
        a->as = NULL;
        return 0;
    }
    int ok = 0;
    if (!AVIStreamReadFormat(a->as, 0, NULL, &n) && n >= (LONG)sizeof(PCMWAVEFORMAT)) {
        WAVEFORMATEX *f = mem_alloc((u32)imax(n, sizeof *f));
        ok = f && !AVIStreamReadFormat(a->as, 0, f, &n) && prepare(a, f);
        mem_free(f);
    }
    if (ok)
        sound_seek(a, 0);
    else
        sound_close(a);
    return ok;
}

void sound_seek(struct sound *a, DWORD ms)
{
    if (!a->as)
        return;
    a->next = imax(AVIStreamTimeToSample(a->as, (LONG)ms), AVIStreamStart(a->as));
    a->base = st((DWORD)AVIStreamSampleToTime(a->as, a->next));
    a->given = 0;
    a->ended = 0;
    for (struct convert *c = a->step; c < a->step + 2; c++) {
        c->kept = c->have = c->at = 0;
        c->fresh = 1;
    }
}

/* up to n bytes of the file's sound as it is; 0 at the end */
static u32 read_file(struct sound *a, u8 *out, u32 n)
{
    LONG bytes = 0, samples = 0;
    if (AVIStreamRead(a->as, a->next, a->unit ? (LONG)(n / a->unit) : 1, out, (LONG)n, &bytes, &samples))
        return 0;
    a->next += samples;
    return samples ? (u32)bytes : 0;
}

/* up to n bytes of the sound after the first k steps; 0 at the end */
static u32 pull(struct sound *a, int k, u8 *out, u32 n)
{
    if (!k)
        return read_file(a, out, n);
    struct convert *c = &a->step[k - 1];
    if (!c->acm)
        return pull(a, k - 1, out, n);
    while (c->at == c->have) {
        u32 got = pull(a, k - 1, c->h.pbSrc + c->kept, c->size - c->kept);
        c->have = c->at = 0;
        if (!got)
            return 0;
        c->h.cbSrcLength = c->kept + got;
        if (acmStreamConvert(c->acm, &c->h, c->fresh ? ACM_STREAMCONVERTF_START : 0))
            return 0;
        c->fresh = 0;
        c->have = c->h.cbDstLengthUsed;
        c->kept = c->h.cbSrcLength - c->h.cbSrcLengthUsed;
        if (c->kept == c->size)
            return 0;                   /* it takes none of it */
        memmove(c->h.pbSrc, c->h.pbSrc + c->h.cbSrcLengthUsed, c->kept);
    }
    n = n < c->have - c->at ? n : c->have - c->at;
    memcpy(out, c->h.pbDst + c->at, n);
    c->at += n;
    return n;
}

static STREAM_TIME sound_time(const struct sound *a)
{
    return a->base + (STREAM_TIME)(a->given * 10000000 / a->fmt.nAvgBytesPerSec);
}

/* ------------------------------------------------------------ IAudioData */

struct data {
    IAudioData i;
    LONG ref;
    BYTE *buf, *own;                    /* the buffer; ours if the program had none */
    DWORD size, actual;
    WAVEFORMATEX fmt;
};
#define DATA(p) ((struct data *)(p))

static const struct com_if d_ifs[] = { { &IID_IMemoryData, 0 }, { &IID_IAudioData, 0 }, { NULL, 0 } };
static void d_end(struct data *d) { mem_free(d->own); }
COM_OBJECT(d, IAudioData, struct data)

static HRESULT WINAPI d_set_buffer(IAudioData *i, DWORD size, BYTE *buf, DWORD flags)
{
    struct data *d = DATA(i);
    if (!size || flags)
        return E_INVALIDARG;
    BYTE *own = buf ? NULL : mem_alloc(size);
    if (!buf && !own)
        return E_OUTOFMEMORY;
    mem_free(d->own);
    d->own = own;
    d->buf = buf ? buf : own;
    d->size = size;
    d->actual = 0;
    return S_OK;
}
static HRESULT WINAPI d_get_info(IAudioData *i, DWORD *size, BYTE **buf, DWORD *actual)
{
    struct data *d = DATA(i);
    if (!d->buf)
        return MS_E_NOTINIT;
    if (size)
        *size = d->size;
    if (buf)
        *buf = d->buf;
    if (actual)
        *actual = d->actual;
    return S_OK;
}
static HRESULT WINAPI d_set_actual(IAudioData *i, DWORD n)
{
    if (n > DATA(i)->size)
        return E_INVALIDARG;
    DATA(i)->actual = n;
    return S_OK;
}
COM_GET(d_get_format, IAudioData, WAVEFORMATEX, DATA(t)->fmt)

static HRESULT check_pcm(const WAVEFORMATEX *w) { return !w ? E_POINTER : w->wFormatTag != WAVE_FORMAT_PCM ? E_INVALIDARG : S_OK; }

static HRESULT WINAPI d_set_format(IAudioData *i, const WAVEFORMATEX *w)
{
    HRESULT r = check_pcm(w);
    if (r == S_OK) {
        memcpy(&DATA(i)->fmt, w, sizeof(PCMWAVEFORMAT));
        DATA(i)->fmt.cbSize = 0;
    }
    return r;
}
static const IAudioDataVtbl data_vtbl = { d_qi, d_addref, d_release, d_set_buffer, d_get_info, d_set_actual, d_get_format, d_set_format };

HRESULT audio_data_create(REFIID iid, void **out)
{
    struct data *d = mem_alloc(sizeof *d);
    if (!d)
        return E_OUTOFMEMORY;
    d->i.lpVtbl = (IAudioDataVtbl *)&data_vtbl;
    d->ref = 1;
    d->fmt = (WAVEFORMATEX){ .wFormatTag = WAVE_FORMAT_PCM, .nChannels = 1, .nSamplesPerSec = 11025, .nAvgBytesPerSec = 22050,
                             .nBlockAlign = 2, .wBitsPerSample = 16 };
    com_add();
    HRESULT r = d_qi(&d->i, iid, out);
    d_release(&d->i);
    return r;
}

/* ------------------------------------------------------ IAudioStreamSample */

struct asample {
    IAudioStreamSample i;
    LONG ref;
    struct mms *m;
    IAudioData *data;
    STREAM_TIME start, end;
    HRESULT status;
};
#define SAMPLE(p) ((struct asample *)(p))

static const struct com_if as_ifs[] = { { &IID_IStreamSample, 0 }, { &IID_IAudioStreamSample, 0 }, { NULL, 0 } };
static void as_end(struct asample *s)
{
    IAudioData_Release(s->data);
    IAMMultiMediaStream_Release(&s->m->i);
}
COM_OBJECT(as, IAudioStreamSample, struct asample)
COM_GET(as_stream, IAudioStreamSample, IMediaStream *, com_ref(&SAMPLE(t)->m->a.i))
static HRESULT WINAPI as_times(IAudioStreamSample *i, STREAM_TIME *a, STREAM_TIME *b, STREAM_TIME *c)
{
    if (a)
        *a = SAMPLE(i)->start;
    if (b)
        *b = SAMPLE(i)->end;
    if (c)
        *c = st(now_ms(SAMPLE(i)->m));
    return S_OK;
}
static HRESULT WINAPI as_set_times(IAudioStreamSample *i, const STREAM_TIME *a, const STREAM_TIME *b) { return MS_E_INVALIDSTREAMTYPE; }

/* the next piece of the sound into the sample's buffer */
static HRESULT fill(struct asample *s)
{
    struct mms *m = s->m;
    struct sound *a = &m->a;
    BYTE *buf;
    DWORD size, done = 0;
    HRESULT r = IAudioData_GetInfo(s->data, &size, &buf, NULL);
    if (r != S_OK)
        return r;
    HOLD(&m->cs);
    if (a->as && !a->ended)
        for (u32 got; done < size && (got = pull(a, 2, buf + done, size - done)) != 0;)
            done += got;
    s->start = sound_time(a);
    a->given += done;
    s->end = sound_time(a);
    IAudioData_SetActual(s->data, done);
    if (done)
        return S_OK;
    a->ended = 1;
    check_end(m);
    return MS_S_ENDOFSTREAM;
}

static HRESULT WINAPI as_update(IAudioStreamSample *i, DWORD f, HANDLE ev, PAPCFUNC apc, DWORD_PTR arg)
{
    struct asample *s = SAMPLE(i);
    if (f & ~(DWORD)(SSUPDATE_ASYNC | SSUPDATE_CONTINUOUS) || (apc && ev))
        return E_INVALIDARG;
    if (apc)
        return E_NOTIMPL;               /* no APCs in the kernel (our choice) */
    if (s->m->state != STREAMSTATE_RUN)
        return MS_E_NOTRUNNING;
    s->status = fill(s);
    if (ev)
        SetEvent(ev);
    return s->status == S_OK && (ev || f) ? MS_S_PENDING : s->status;
}
static HRESULT WINAPI as_status(IAudioStreamSample *i, DWORD f, DWORD ms) { return SAMPLE(i)->status; }
static HRESULT WINAPI as_data(IAudioStreamSample *i, IAudioData **out)
{
    if (!out)
        return E_POINTER;
    *out = com_ref(SAMPLE(i)->data);
    return S_OK;
}
static const IAudioStreamSampleVtbl asample_vtbl = {
    as_qi, as_addref, as_release, as_stream, as_times, as_set_times, as_update, as_status, as_data,
};

/* ------------------------------------------------------- IAudioMediaStream */

#define SOUND(p) ((struct sound *)(p))
static const struct com_if a_ifs[] = { { &IID_IMediaStream, 0 }, { &IID_IAudioMediaStream, 0 }, { NULL, 0 } };
/* its references are the multimedia stream's */
static HRESULT WINAPI a_qi(IAudioMediaStream *s, REFIID iid, void **out) { return com_query(s, &SOUND(s)->m->ref, a_ifs, iid, out); }
static ULONG WINAPI a_addref(IAudioMediaStream *s) { return IAMMultiMediaStream_AddRef(&SOUND(s)->m->i); }
static ULONG WINAPI a_release(IAudioMediaStream *s) { return IAMMultiMediaStream_Release(&SOUND(s)->m->i); }
COM_GET(a_mms, IAudioMediaStream, IMultiMediaStream *, com_ref(&SOUND(t)->m->i))
static HRESULT WINAPI a_info(IAudioMediaStream *s, MSPID *id, STREAM_TYPE *t)
{
    if (id)
        *id = MSPID_PrimaryAudio;
    if (t)
        *t = STREAMTYPE_READ;
    return S_OK;
}
static HRESULT WINAPI a_same(IAudioMediaStream *s, IMediaStream *o, DWORD f) { return E_NOTIMPL; }
static HRESULT WINAPI a_shared(IAudioMediaStream *s, IStreamSample *e, DWORD f, IStreamSample **out)
{
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI a_eos(IAudioMediaStream *s, DWORD f) { return MS_E_INVALIDSTREAMTYPE; }

static HRESULT WINAPI a_get_format(IAudioMediaStream *s, WAVEFORMATEX *w)
{
    if (!w)
        return E_POINTER;
    if (!SOUND(s)->as)
        return MS_E_NOSTREAM;
    *w = SOUND(s)->fmt;
    return S_OK;
}
static HRESULT WINAPI a_set_format(IAudioMediaStream *s, const WAVEFORMATEX *w)
{
    struct sound *a = SOUND(s);
    HRESULT r = check_pcm(w);
    if (r != S_OK)
        return r;
    if (a->as)
        return same_format(&a->fmt, w) ? S_OK : E_INVALIDARG;
    memcpy(&a->fmt, w, sizeof(PCMWAVEFORMAT));
    return S_OK;
}

static HRESULT WINAPI a_create(IAudioMediaStream *s, IAudioData *data, DWORD f, IAudioStreamSample **out)
{
    struct sound *a = SOUND(s);
    if (!out || !data)
        return E_POINTER;
    *out = NULL;
    WAVEFORMATEX w;
    DWORD size;
    if (f || IAudioData_GetInfo(data, &size, NULL, NULL) != S_OK)
        return E_INVALIDARG;
    if (a->as && (FAILED(IAudioData_GetFormat(data, &w)) || !same_format(&w, &a->fmt)))
        return E_INVALIDARG;
    struct asample *p = mem_alloc(sizeof *p);
    if (!p)
        return E_OUTOFMEMORY;
    p->i.lpVtbl = (IAudioStreamSampleVtbl *)&asample_vtbl;
    p->ref = 1;
    p->m = a->m;
    p->data = com_ref(data);
    IAMMultiMediaStream_AddRef(&p->m->i);
    com_add();
    *out = &p->i;
    return S_OK;
}

/* a sample with a buffer of its own, half a second */
static HRESULT WINAPI a_alloc(IAudioMediaStream *s, DWORD f, IStreamSample **out)
{
    struct sound *a = SOUND(s);
    IAudioData *d;
    if (!out)
        return E_POINTER;
    *out = NULL;
    HRESULT r = audio_data_create(&IID_IAudioData, (void **)&d);
    if (r != S_OK)
        return r;
    if (a->as)
        IAudioData_SetFormat(d, &a->fmt);
    r = IAudioData_SetBuffer(d, a->as ? a->fmt.nAvgBytesPerSec / 2 / a->fmt.nBlockAlign * a->fmt.nBlockAlign : 11024, NULL, 0);
    if (r == S_OK)
        r = a_create(s, d, 0, (IAudioStreamSample **)out);
    IAudioData_Release(d);
    return r;
}

static const IAudioMediaStreamVtbl sound_vtbl = {
    a_qi, a_addref, a_release, a_mms, a_info, a_same, a_alloc, a_shared, a_eos, a_get_format, a_set_format, a_create,
};

void sound_init(struct mms *m)
{
    m->a.i.lpVtbl = (IAudioMediaStreamVtbl *)&sound_vtbl;
    m->a.m = m;
}
