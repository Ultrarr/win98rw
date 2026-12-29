/* PCM waves referenced by segment wave tracks. The object owns the
 * samples. Each playback has its own secondary DirectSound buffer.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "perf.h"

struct pcm {
    LONG ref;
    WAVEFORMATEX fmt;
    IStream *stream;
    u64 start;
    u32 bytes, ahead;              /* read-ahead only for waves marked streaming */
    u8 data[];
};

static void pcm_drop(struct pcm *pcm)
{
    if (pcm && !InterlockedDecrement(&pcm->ref)) {
        com_drop(pcm->stream);
        mem_free(pcm);
    }
}

struct wave {
    IUnknown iface;
    LONG ref;
    struct dmobj o;
    struct pcm *pcm;
};
static const struct com_if wav_ifs[] = { DMOBJ_IFS(struct wave, o), { NULL, 0 } };
static void wav_end(struct wave *w) { pcm_drop(w->pcm); }
COM_OBJECT(wav, IUnknown, struct wave)
static const IUnknownVtbl wav_vt = { wav_qi, wav_addref, wav_release };

static HRESULT parse(const u8 *mem, u32 size, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    if (!riff_open(mem, size, &c) || c.id != ID_RIFF || c.type != FCC('W', 'A', 'V', 'E'))
        return DMUS_E_UNSUPPORTED_STREAM;
    desc_from_riff(&c, d);
    return S_OK;
}

static HRESULT set_pcm(struct wave *w, const struct chunk *fmt, const u8 *data, u32 bytes,
                       IStream *stream, u64 start, DWORD ahead)
{
    WAVEFORMATEX f;
    chunk_get(fmt, &f, sizeof f);
    f.cbSize = 0;
    if (f.wFormatTag != WAVE_FORMAT_PCM || (f.nChannels != 1 && f.nChannels != 2) ||
        (f.wBitsPerSample != 8 && f.wBitsPerSample != 16) ||
        f.nBlockAlign != f.nChannels * (f.wBitsPerSample / 8) ||
        f.nSamplesPerSec < 100 || f.nSamplesPerSec > 200000 ||
        f.nAvgBytesPerSec != f.nSamplesPerSec * f.nBlockAlign || bytes % f.nBlockAlign)
        return DMUS_E_UNSUPPORTED_STREAM;
    if (bytes > 0x7fffffff - sizeof(struct pcm))
        return E_OUTOFMEMORY;
    struct pcm *pcm = mem_alloc(sizeof *pcm + (stream ? 0 : bytes));
    if (!pcm)
        return E_OUTOFMEMORY;
    pcm->ref = 1;
    pcm->fmt = f;
    pcm->bytes = bytes;
    pcm->ahead = ahead;
    if (stream) {
        pcm->stream = com_ref(stream);
        pcm->start = start;
    } else
        memcpy(pcm->data, data, bytes);
    pcm_drop(w->pcm);
    w->pcm = pcm;
    return S_OK;
}
static DWORD read_ahead(const struct chunk *form)
{
    struct chunk h;
    DMUS_IO_WAVE_HEADER wh = { 0 };
    if (riff_find(form, DMUS_FOURCC_WAVEHEADER_CHUNK, 0, &h))
        chunk_get(&h, &wh, sizeof wh);
    if (!(wh.dwFlags & DMUS_WAVEF_STREAMING))
        return 0;
    return wh.rtReadAhead < 1000000 ? 2500000 : wh.rtReadAhead > 10000000 ? 10000000 : wh.rtReadAhead;
}

static HRESULT load(void *of, u8 **mem, u32 size, IStream *src)
{
    struct wave *w = of;
    struct chunk c, fmt, data;
    if (!riff_open(*mem, size, &c) || c.id != ID_RIFF || c.type != FCC('W', 'A', 'V', 'E') ||
        !riff_find(&c, FCC('f', 'm', 't', ' '), 0, &fmt) || fmt.size < 16 ||
        !riff_find(&c, FCC('d', 'a', 't', 'a'), 0, &data) || !data.size)
        return DMUS_E_INVALIDFILE;
    HRESULT hr = set_pcm(w, &fmt, data.data, data.size, NULL, 0, read_ahead(&c));
    if (SUCCEEDED(hr))
        desc_from_riff(&c, &w->o.desc);
    return hr;
}

static int read_at(IStream *s, u64 pos, void *buf, u32 size)
{
    LARGE_INTEGER at = { .QuadPart = pos };
    ULONG got = 0;
    return IStream_Seek(s, at, STREAM_SEEK_SET, NULL) == S_OK &&
           IStream_Read(s, buf, size, &got) == S_OK && got == size;
}

/* Scan on a clone, skipping the data chunk. Keep only the small RIFF
 * headers. Non-streaming waves follow the usual in-memory load path. */
static HRESULT scan_wave(struct wave *w, IStream *s, u64 base, u64 length, u64 *end)
{
    u32 form[3];
    if (length < 12 || !read_at(s, base, form, 12) || form[0] != ID_RIFF ||
        form[2] != FCC('W', 'A', 'V', 'E') || form[1] < 4 || form[1] > length - 8)
        return DMUS_E_INVALIDFILE;
    *end = base + 8 + form[1];
    u64 start = 0;
    u32 bytes = 0, used = 0;
    u8 *headers = NULL;
    HRESULT hr = DMUS_E_INVALIDFILE;
    for (u64 pos = base + 12; pos + 8 <= *end;) {
        u32 h[2];
        if (!read_at(s, pos, h, 8) || h[1] > *end - pos - 8)
            goto done;
        u64 next = pos + 8 + h[1] + (h[1] & 1);
        if (h[0] == FCC('d', 'a', 't', 'a')) {
            if (!start) {
                start = pos + 8;
                bytes = h[1];
            }
        } else if (h[0] == DMUS_FOURCC_WAVEHEADER_CHUNK || h[0] == FCC('f', 'm', 't', ' ') ||
                   h[0] == DMUS_FOURCC_GUID_CHUNK || h[0] == DMUS_FOURCC_VERSION_CHUNK ||
                   h[0] == DMUS_FOURCC_CATEGORY_CHUNK || h[0] == ID_LIST) {
            if (next - pos > 65536 - used) {
                hr = S_FALSE;
                goto done;
            }
            u8 *tmp = mem_grow(headers, used + (u32)(next - pos));
            if (!tmp) {
                hr = E_OUTOFMEMORY;
                goto done;
            }
            headers = tmp;
            if (!read_at(s, pos, headers + used, 8 + h[1]))
                goto done;
            used += (u32)(next - pos);
        }
        pos = next;
    }
    struct chunk root = { ID_RIFF, form[2], used, headers }, fmt;
    DWORD ahead = read_ahead(&root);
    if (!ahead && bytes <= 262144) {
        hr = S_FALSE;
        goto done;
    }
    if (!bytes || !riff_find(&root, FCC('f', 'm', 't', ' '), 0, &fmt) || fmt.size < 16)
        goto done;
    hr = set_pcm(w, &fmt, NULL, bytes, s, start, ahead);
    if (hr == S_OK)
        desc_from_riff(&root, &w->o.desc);
done:
    mem_free(headers);
    return hr;
}

static HRESULT load_stream(void *of, IStream *src)
{
    /* Memory descriptors borrow caller storage. Copy them as usual.
     * A loader-bound stream would also create a reference cycle. */
    IDirectMusicLoader *loader;
    if (SUCCEEDED(stream_loader(src, &loader))) {
        IDirectMusicLoader_Release(loader);
        return S_FALSE;
    }
    IStream *s = NULL;
    if (IStream_Clone(src, &s) != S_OK || !s)
        return S_FALSE;
    LARGE_INTEGER zero = { 0 };
    ULARGE_INTEGER base, limit;
    HRESULT hr = S_FALSE;
    if (IStream_Seek(s, zero, STREAM_SEEK_CUR, &base) == S_OK &&
        IStream_Seek(s, zero, STREAM_SEEK_END, &limit) == S_OK && limit.QuadPart >= base.QuadPart) {
        u64 end;
        hr = scan_wave(of, s, base.QuadPart, limit.QuadPart - base.QuadPart, &end);
        if (hr == S_OK) {
            LARGE_INTEGER at = { .QuadPart = end };
            IStream_Seek(src, at, STREAM_SEEK_SET, NULL);
        }
    }
    IStream_Release(s);
    return hr;
}

static const struct dmobj_kind wave_kind = { &CLSID_DirectSoundWave, 0, parse, load };

HRESULT wave_create(REFIID r, void **out)
{
    struct wave *w = mem_alloc(sizeof *w);
    if (!w)
        return E_OUTOFMEMORY;
    w->iface.lpVtbl = (IUnknownVtbl *)&wav_vt;
    dmobj_init(&w->o, w, &wave_kind);
    w->o.load_stream = load_stream;
    w->ref = 1;
    com_add();
    HRESULT hr = wav_qi(&w->iface, r, out);
    wav_release(&w->iface);
    return hr;
}

/* A loop belongs to a wave item, not to the sample in the loader cache.
 * Its bounds in the file are inclusive sample frames. During playback a
 * separate instance owns the buffer and a snapshot of the PCM source. */
struct voice {
    IUnknown iface;
    LONG ref;
    IUnknown *source;
    DWORD first, last;
    struct pcm *pcm;
    IStream *stream;
    IDirectSoundBuffer *buf;
    DWORD pos, end, repeat;             /* bytes in the source */
    DWORD size, cursor;                /* bytes in the DirectSound ring */
    REFERENCE_TIME stop;
};
static const struct com_if voice_ifs[] = { { NULL, 0 } };
static void voice_end(struct voice *v)
{
    com_drop(v->source);
    com_drop(v->stream);
    com_drop(v->buf);
    pcm_drop(v->pcm);
}
COM_OBJECT(voice, IUnknown, struct voice)
static const IUnknownVtbl voice_vt = { voice_qi, voice_addref, voice_release };

IUnknown *wave_region(IUnknown *source, DWORD first, DWORD last)
{
    struct voice *v = mem_alloc(sizeof *v);
    if (!v)
        return NULL;
    v->iface.lpVtbl = (IUnknownVtbl *)&voice_vt;
    v->ref = 1;
    v->source = com_ref(source);
    v->first = first;
    v->last = last;
    com_add();
    return &v->iface;
}

/* Write an intro once, then wrap only the requested region. After a
 * one-shot, silence must replace old samples before the buffer wraps. */
static int fill(struct voice *v, u8 *dst, DWORD n)
{
    u8 *start = dst;
    while (n) {
        if (v->pos == v->end) {
            if (v->repeat == v->end) {
                memset(dst, v->pcm->fmt.wBitsPerSample == 8 ? 128 : 0, n);
                break;
            }
            v->pos = v->repeat;
        }
        DWORD count = v->end - v->pos;
        if (count > n)
            count = n;
        if (v->pos >= v->repeat && (DWORD)(dst - start) >= v->end - v->repeat)
            memcpy(dst, dst - (v->end - v->repeat), count);
        else if (v->stream) {
            if (!read_at(v->stream, v->pcm->start + v->pos, dst, count))
                return 0;
        } else
            memcpy(dst, v->pcm->data + v->pos, count);
        v->pos += count;
        dst += count;
        n -= count;
    }
    return 1;
}

static HRESULT refill(struct voice *v, DWORD bytes)
{
    if (!bytes)
        return S_OK;
    void *a, *b;
    DWORD na, nb;
    HRESULT hr = IDirectSoundBuffer_Lock(v->buf, v->cursor, bytes, &a, &na, &b, &nb, 0);
    if (FAILED(hr))
        return hr;
    int ok = fill(v, a, na) && fill(v, b, nb);
    v->cursor = (v->cursor + bytes) % v->size;
    hr = IDirectSoundBuffer_Unlock(v->buf, a, na, b, nb);
    return ok ? hr : E_FAIL;
}

static HRESULT start_voice(struct perf *p, struct voice *v, DMUS_WAVE_PMSG *m, DWORD first, DWORD last)
{
    struct pcm *pcm = v->pcm;
    DWORD align = pcm->fmt.nBlockAlign, frames = pcm->bytes / align;
    DWORD rate = pcm->fmt.nSamplesPerSec;
    u64 offset = m->rtStartOffset;
    u64 frame = offset / 10000000 * rate + (offset % 10000000) * rate / 10000000;
    v->end = v->repeat = pcm->bytes;
    /* SE plays a streaming wave through to its tail even when the item
     * gives a loop region. Its start offset still applies. */
    if (!pcm->ahead && last && first <= last && last < frames) {
        v->end = (last + 1) * align;
        v->repeat = first * align;
        if (frame > last)
            frame = first + (frame - first) % (last + 1 - first);
    }
    v->pos = frame < frames ? (DWORD)frame * align : 0;
    if (pcm->stream && (IStream_Clone(pcm->stream, &v->stream) != S_OK || !v->stream))
        return E_FAIL;
    DWORD ahead = pcm->ahead ? pcm->ahead : 2500000;
    DWORD ring = (DWORD)((u64)rate * ahead / 10000000) * align;
    int stream = v->repeat < v->end || v->end - v->pos > ring || (m->bFlags & DMUS_WAVEF_STREAMING);
    v->size = stream ? ring : v->end - v->pos;
    DSBUFFERDESC desc = { 0 };
    desc.dwSize = sizeof desc;
    desc.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_GLOBALFOCUS;
    desc.dwBufferBytes = v->size;
    desc.lpwfxFormat = &pcm->fmt;
    HRESULT hr = IDirectSound_CreateSoundBuffer(p->ds, &desc, &v->buf, NULL);
    if (SUCCEEDED(hr))
        hr = refill(v, v->size);
    if (SUCCEEDED(hr) && m->lVolume)
        hr = IDirectSoundBuffer_SetVolume(v->buf, m->lVolume);
    if (SUCCEEDED(hr))
        hr = IDirectSoundBuffer_Play(v->buf, 0, 0, stream ? DSBPLAY_LOOPING : 0);
    if (!stream)
        v->size = 0;
    return hr;
}

/* Keep the musical end for segment flushes. Wake sooner in reference
 * time to refill only the bytes already played by DirectSound. */
HRESULT wave_play(struct perf *p, DMUS_WAVE_PMSG *m)
{
    if (m->dwSize < sizeof *m || !m->punkUser)
        return DMUS_S_FREE;
    struct voice *v = m->punkUser->lpVtbl == &voice_vt ? (struct voice *)m->punkUser : NULL;
    REFERENCE_TIME now = perf_now(p);
    if (m->bFlags & DMUS_WAVEF_OFF) {
        DWORD play;
        if (!v || !v->buf || !v->size || now >= v->stop ||
            FAILED(IDirectSoundBuffer_GetCurrentPosition(v->buf, &play, NULL)) ||
            FAILED(refill(v, (play + v->size - v->cursor) % v->size)))
            return DMUS_S_FREE;
    } else {
        IUnknown *src = v ? v->source : m->punkUser;
        if (!src || src->lpVtbl != &wav_vt || m->rtDuration <= 0 || m->rtDuration > MT_MAX ||
            m->mtTime > MT_MAX - m->rtDuration || m->rtStartOffset < 0)
            return DMUS_S_FREE;
        MUSIC_TIME end = m->mtTime + (MUSIC_TIME)m->rtDuration;
        REFERENCE_TIME stop = mt2rt(p, end);
        struct pcm *pcm = ((struct wave *)src)->pcm;
        if (stop <= now || m->rtStartOffset >= stop - now || !pcm ||
            (!p->ds && !(p->ds = dm_new_dsound(NULL))))
            return DMUS_S_FREE;
        struct voice *active = (struct voice *)wave_region(NULL, 0, 0);
        if (!active)
            return DMUS_S_FREE;
        active->pcm = pcm;
        InterlockedIncrement(&pcm->ref);
        active->stop = stop - m->rtStartOffset;
        if (FAILED(start_voice(p, active, m, v ? v->first : 0, v ? v->last : 0))) {
            voice_release(&active->iface);
            return DMUS_S_FREE;
        }
        com_drop(m->punkUser);
        v = active;
        m->punkUser = &v->iface;
        m->bFlags |= DMUS_WAVEF_OFF;
        m->mtTime = end;
    }
    m->rtTime = v->size && now + 200000 < v->stop ? now + 200000 : v->stop;
    return DMUS_S_REQUEUE;
}
