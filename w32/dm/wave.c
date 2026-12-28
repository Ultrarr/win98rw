/* PCM waves referenced by segment wave tracks. The object owns the
 * samples. Each playback has its own secondary DirectSound buffer.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "perf.h"

struct wave {
    IUnknown iface;
    LONG ref;
    struct dmobj o;
    WAVEFORMATEX fmt;
    u8 *data;
    u32 bytes;
};
static const struct com_if wav_ifs[] = { DMOBJ_IFS(struct wave, o), { NULL, 0 } };
static void wav_end(struct wave *w) { mem_free(w->data); }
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

static HRESULT load(void *of, u8 **mem, u32 size, IStream *src)
{
    struct wave *w = of;
    struct chunk c, fmt, data;
    if (!riff_open(*mem, size, &c) || c.id != ID_RIFF || c.type != FCC('W', 'A', 'V', 'E') ||
        !riff_find(&c, FCC('f', 'm', 't', ' '), 0, &fmt) || fmt.size < 16 ||
        !riff_find(&c, FCC('d', 'a', 't', 'a'), 0, &data) || !data.size)
        return DMUS_E_INVALIDFILE;
    WAVEFORMATEX f;
    chunk_get(&fmt, &f, sizeof f);
    f.cbSize = 0;
    if (f.wFormatTag != WAVE_FORMAT_PCM || (f.nChannels != 1 && f.nChannels != 2) ||
        (f.wBitsPerSample != 8 && f.wBitsPerSample != 16) ||
        f.nBlockAlign != f.nChannels * (f.wBitsPerSample / 8) ||
        f.nSamplesPerSec < 100 || f.nSamplesPerSec > 200000 ||
        f.nAvgBytesPerSec != f.nSamplesPerSec * f.nBlockAlign || data.size % f.nBlockAlign)
        return DMUS_E_UNSUPPORTED_STREAM;
    u8 *samples = mem_alloc(data.size);
    if (!samples)
        return E_OUTOFMEMORY;
    memcpy(samples, data.data, data.size);
    mem_free(w->data);
    w->data = samples;
    w->bytes = data.size;
    w->fmt = f;
    desc_from_riff(&c, &w->o.desc);
    return S_OK;
}
static const struct dmobj_kind wave_kind = { &CLSID_DirectSoundWave, 0, parse, load };

HRESULT wave_create(REFIID r, void **out)
{
    struct wave *w = mem_alloc(sizeof *w);
    if (!w)
        return E_OUTOFMEMORY;
    w->iface.lpVtbl = (IUnknownVtbl *)&wav_vt;
    dmobj_init(&w->o, w, &wave_kind);
    w->ref = 1;
    com_add();
    HRESULT hr = wav_qi(&w->iface, r, out);
    wav_release(&w->iface);
    return hr;
}

/* Run at the event time. Requeue the message as the stop event,
 * retaining the buffer until then or until the segment is flushed. */
HRESULT wave_play(struct perf *p, DMUS_WAVE_PMSG *m)
{
    if (m->dwSize < sizeof *m || !m->punkUser || (m->bFlags & DMUS_WAVEF_OFF) ||
        m->punkUser->lpVtbl != &wav_vt || m->rtDuration <= 0 || m->rtDuration > MT_MAX ||
        m->mtTime > MT_MAX - m->rtDuration)
        return DMUS_S_FREE;
    struct wave *w = (struct wave *)m->punkUser;
    if (!w->data || (!p->ds && !(p->ds = dm_new_dsound(NULL))))
        return DMUS_S_FREE;
    DSBUFFERDESC desc = { 0 };
    desc.dwSize = sizeof desc;
    desc.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_GLOBALFOCUS;
    desc.dwBufferBytes = w->bytes;
    desc.lpwfxFormat = &w->fmt;
    IDirectSoundBuffer *buf = NULL;
    if (FAILED(IDirectSound_CreateSoundBuffer(p->ds, &desc, &buf, NULL)))
        return DMUS_S_FREE;
    void *dst;
    DWORD n;
    HRESULT hr = IDirectSoundBuffer_Lock(buf, 0, w->bytes, &dst, &n, NULL, NULL, 0);
    if (SUCCEEDED(hr)) {
        if (n == w->bytes)
            memcpy(dst, w->data, n);
        hr = IDirectSoundBuffer_Unlock(buf, dst, n, NULL, 0);
        if (n != w->bytes)
            hr = E_FAIL;
    }
    if (SUCCEEDED(hr) && m->lVolume)
        hr = IDirectSoundBuffer_SetVolume(buf, m->lVolume);
    if (SUCCEEDED(hr))
        hr = IDirectSoundBuffer_Play(buf, 0, 0, 0);
    if (FAILED(hr)) {
        IDirectSoundBuffer_Release(buf);
        return DMUS_S_FREE;
    }
    com_drop(m->punkUser);
    m->punkUser = (IUnknown *)buf;
    m->bFlags |= DMUS_WAVEF_OFF;
    m->mtTime += (MUSIC_TIME)m->rtDuration;
    m->rtTime = mt2rt(p, m->mtTime);
    return DMUS_S_REQUEUE;
}
