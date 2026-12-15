/* DSDMO.DLL, the COM side (docs/cleanroom/dsfx.md): one object per effect
 * serving IMediaObject (streaming: ProcessInput/ProcessOutput),
 * IMediaObjectInPlace (what DirectSound uses), IMediaParams and
 * IMediaParamInfo (the parameters by index, with envelopes), and the
 * effect's IDirectSoundFX* interface; objects can be aggregated. The
 * class factory makes them for CoCreateInstance and for DSOUND.DLL.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "dsdmo.h"
#include <dsound.h>
#include <mediaobj.h>
#include <medparam.h>
#include <mediaerr.h>
#ifndef DMO_INPUT_STREAMF_WHOLE_SAMPLES     /* dmo.h's stream flags, not in every MinGW */
#define DMO_INPUT_STREAMF_WHOLE_SAMPLES 0x1
#define DMO_INPUT_STREAMF_FIXED_SAMPLE_SIZE 0x4
#define DMO_OUTPUT_STREAMF_WHOLE_SAMPLES 0x1
#define DMO_OUTPUT_STREAMF_FIXED_SAMPLE_SIZE 0x4
#endif

DEFINE_GUID(IID_IUnknown_, 0x00000000, 0x0000, 0x0000, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);
DEFINE_GUID(IID_IClassFactory_, 0x00000001, 0x0000, 0x0000, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);
DEFINE_GUID(MEDIATYPE_Audio_, 0x73647561, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71);
DEFINE_GUID(MEDIASUBTYPE_PCM_, 0x00000001, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71);
DEFINE_GUID(MEDIASUBTYPE_IEEE_FLOAT_, 0x00000003, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71);
DEFINE_GUID(FORMAT_WaveFormatEx_, 0x05589F81, 0xC356, 0x11CE, 0xBF, 0x01, 0x00, 0xAA, 0x00, 0x55, 0x59, 0x5A);
DEFINE_GUID(GUID_TIME_REFERENCE_, 0x93AD712B, 0xDAA0, 0x4FFE, 0xBC, 0x81, 0xB0, 0xCE, 0x50, 0x0F, 0xCD, 0xD9);

static int same(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }

/* ============================================================ the effects */

/* a parameter: its type in the DSFX structure, range, default, unit, name,
 * and for MPT_ENUM the names of its values */
enum { T_FLOAT, T_LONG, T_DWORD };
struct param {
    u8 st, mp;                          /* structure type, MP_TYPE */
    float min, max, def;
    const WCHAR *unit, *label, *enums;  /* enums: names, each ending with 0 */
};

#define F(lo, hi, d, u, l) { T_FLOAT, MPT_FLOAT, lo, hi, d, u, l, NULL }
#define L(lo, hi, d, u, l) { T_LONG, MPT_INT, lo, hi, d, u, l, NULL }
#define E(lo, hi, d, l, e) { T_LONG, MPT_ENUM, lo, hi, d, L"", l, e }

static const struct param p_gargle[] = {
    { T_DWORD, MPT_INT, 1, 1000, 20, L"Hz", L"Rate", NULL },
    { T_DWORD, MPT_ENUM, 0, 1, 0, L"", L"WaveShape", L"Triangle\0Square\0" },
};
static const struct param p_chorus[] = {
    F(0, 100, 50, L"%", L"WetDryMix"), F(0, 100, 10, L"%", L"Depth"), F(-99, 99, 25, L"%", L"Feedback"),
    F(0, 10, 1.1f, L"Hz", L"Frequency"), E(0, 1, 1, L"WaveShape", L"Triangle\0Sine\0"),
    F(0, 20, 16, L"ms", L"Delay"), E(0, 4, 3, L"Phase", L"-180\0-90\0" L"0\0" L"90\0" L"180\0"),
};
static const struct param p_flanger[] = {
    F(0, 100, 50, L"%", L"WetDryMix"), F(0, 100, 100, L"%", L"Depth"), F(-99, 99, -50, L"%", L"Feedback"),
    F(0, 10, 0.25f, L"Hz", L"Frequency"), E(0, 1, 1, L"WaveShape", L"Triangle\0Sine\0"),
    F(0, 4, 2, L"ms", L"Delay"), E(0, 4, 2, L"Phase", L"-180\0-90\0" L"0\0" L"90\0" L"180\0"),
};
static const struct param p_echo[] = {
    F(0, 100, 50, L"%", L"WetDryMix"), F(0, 100, 50, L"%", L"Feedback"), F(1, 2000, 500, L"ms", L"LeftDelay"),
    F(1, 2000, 500, L"ms", L"RightDelay"), { T_LONG, MPT_BOOL, 0, 1, 0, L"", L"PanDelay", NULL },
};
static const struct param p_dist[] = {
    F(-60, 0, -18, L"dB", L"Gain"), F(0, 100, 15, L"%", L"Edge"), F(100, 8000, 2400, L"Hz", L"PostEQCenterFrequency"),
    F(100, 8000, 2400, L"Hz", L"PostEQBandwidth"), F(100, 8000, 8000, L"Hz", L"PreLowpassCutoff"),
};
static const struct param p_comp[] = {
    F(-60, 60, 0, L"dB", L"Gain"), F(0.01f, 500, 10, L"ms", L"Attack"), F(50, 3000, 200, L"ms", L"Release"),
    F(-60, 0, -20, L"dB", L"Threshold"), F(1, 100, 3, L"", L"Ratio"), F(0, 4, 4, L"ms", L"Predelay"),
};
static const struct param p_peq[] = {
    F(80, 16000, 8000, L"Hz", L"Center"), F(1, 36, 12, L"Semitones", L"Bandwidth"), F(-15, 15, 0, L"dB", L"Gain"),
};
static const struct param p_i3dl2[] = {
    L(-10000, 0, -1000, L"mB", L"Room"), L(-10000, 0, -100, L"mB", L"RoomHF"),
    F(0, 10, 0, L"", L"RoomRolloffFactor"), F(0.1f, 20, 1.49f, L"s", L"DecayTime"),
    F(0.1f, 2, 0.83f, L"", L"DecayHFRatio"), L(-10000, 1000, -2602, L"mB", L"Reflections"),
    F(0, 0.3f, 0.007f, L"s", L"ReflectionsDelay"), L(-10000, 2000, 200, L"mB", L"Reverb"),
    F(0, 0.1f, 0.011f, L"s", L"ReverbDelay"), F(0, 100, 100, L"%", L"Diffusion"),
    F(0, 100, 100, L"%", L"Density"), F(20, 20000, 5000, L"Hz", L"HFReference"),
};
static const struct param p_waves[] = {
    F(-96, 0, 0, L"dB", L"InGain"), F(-96, 0, 0, L"dB", L"ReverbMix"), F(0.001f, 3000, 1000, L"ms", L"ReverbTime"),
    F(0.001f, 0.999f, 0.001f, L"", L"HighFreqRTRatio"),
};

struct fxclass {
    const GUID *clsid, *iid;
    const struct param *p;
    u32 np;
    u8 no8;                             /* takes no 8-bit sound (the Waves reverb) */
};
#define CLS(c, i, p, n8) { &c, &i, p, sizeof p / sizeof p[0], n8 }
static const struct fxclass classes[FX_COUNT] = {
    [FX_GARGLE] = CLS(GUID_DSFX_STANDARD_GARGLE, IID_IDirectSoundFXGargle, p_gargle, 0),
    [FX_CHORUS] = CLS(GUID_DSFX_STANDARD_CHORUS, IID_IDirectSoundFXChorus, p_chorus, 0),
    [FX_FLANGER] = CLS(GUID_DSFX_STANDARD_FLANGER, IID_IDirectSoundFXFlanger, p_flanger, 0),
    [FX_ECHO] = CLS(GUID_DSFX_STANDARD_ECHO, IID_IDirectSoundFXEcho, p_echo, 0),
    [FX_DISTORTION] = CLS(GUID_DSFX_STANDARD_DISTORTION, IID_IDirectSoundFXDistortion, p_dist, 0),
    [FX_COMPRESSOR] = CLS(GUID_DSFX_STANDARD_COMPRESSOR, IID_IDirectSoundFXCompressor, p_comp, 0),
    [FX_PARAMEQ] = CLS(GUID_DSFX_STANDARD_PARAMEQ, IID_IDirectSoundFXParamEq, p_peq, 0),
    [FX_I3DL2] = CLS(GUID_DSFX_STANDARD_I3DL2REVERB, IID_IDirectSoundFXI3DL2Reverb, p_i3dl2, 0),
    [FX_WAVES] = CLS(GUID_DSFX_WAVES_REVERB, IID_IDirectSoundFXWavesReverb, p_waves, 1),
};

/* the I3DL2 environment presets (the I3DL2 guideline's values, as
 * dsound.h gives them) */
static const DSFXI3DL2Reverb presets[] = {
    { I3DL2_ENVIRONMENT_PRESET_DEFAULT }, { I3DL2_ENVIRONMENT_PRESET_GENERIC },
    { I3DL2_ENVIRONMENT_PRESET_PADDEDCELL }, { I3DL2_ENVIRONMENT_PRESET_ROOM },
    { I3DL2_ENVIRONMENT_PRESET_BATHROOM }, { I3DL2_ENVIRONMENT_PRESET_LIVINGROOM },
    { I3DL2_ENVIRONMENT_PRESET_STONEROOM }, { I3DL2_ENVIRONMENT_PRESET_AUDITORIUM },
    { I3DL2_ENVIRONMENT_PRESET_CONCERTHALL }, { I3DL2_ENVIRONMENT_PRESET_CAVE },
    { I3DL2_ENVIRONMENT_PRESET_ARENA }, { I3DL2_ENVIRONMENT_PRESET_HANGAR },
    { I3DL2_ENVIRONMENT_PRESET_CARPETEDHALLWAY }, { I3DL2_ENVIRONMENT_PRESET_HALLWAY },
    { I3DL2_ENVIRONMENT_PRESET_STONECORRIDOR }, { I3DL2_ENVIRONMENT_PRESET_ALLEY },
    { I3DL2_ENVIRONMENT_PRESET_FOREST }, { I3DL2_ENVIRONMENT_PRESET_CITY },
    { I3DL2_ENVIRONMENT_PRESET_MOUNTAINS }, { I3DL2_ENVIRONMENT_PRESET_QUARRY },
    { I3DL2_ENVIRONMENT_PRESET_PLAIN }, { I3DL2_ENVIRONMENT_PRESET_PARKINGLOT },
    { I3DL2_ENVIRONMENT_PRESET_SEWERPIPE }, { I3DL2_ENVIRONMENT_PRESET_UNDERWATER },
    { I3DL2_ENVIRONMENT_PRESET_SMALLROOM }, { I3DL2_ENVIRONMENT_PRESET_MEDIUMROOM },
    { I3DL2_ENVIRONMENT_PRESET_LARGEROOM }, { I3DL2_ENVIRONMENT_PRESET_MEDIUMHALL },
    { I3DL2_ENVIRONMENT_PRESET_LARGEHALL }, { I3DL2_ENVIRONMENT_PRESET_PLATE },
};
#define NPRESETS (sizeof presets / sizeof presets[0])

/* ============================================================== an object */

struct env {                            /* one parameter's envelope */
    MP_ENVELOPE_SEGMENT *seg;
    u32 n, cap;
};

struct dmo {
    const void *const *vt_unk;          /* the inner IUnknown (aggregation) */
    const void *const *vt_mo;           /* IMediaObject */
    const void *const *vt_ip;           /* IMediaObjectInPlace */
    const void *const *vt_mp;           /* IMediaParams */
    const void *const *vt_mpi;          /* IMediaParamInfo */
    const void *const *vt_fx;           /* IDirectSoundFX* */
    IUnknown *outer;                    /* who gets the interfaces' QueryInterface, AddRef, Release */
    LONG ref;
    const struct fxclass *cls;
    CRITICAL_SECTION cs;
    struct fx fx;
    WAVEFORMATEX in, out;
    u8 have_in, have_out;
    DWORD preset;                       /* I3DL2: the last preset set */
    struct env env[FX_MAXP];
    u8 has_env;
    LONGLONG clock;                     /* 100 ns: the time of the next sample (no time given) */
    /* the input ProcessInput holds */
    IMediaBuffer *inbuf;
    BYTE *indata;
    DWORD inlen, inflags;
    REFERENCE_TIME intime;
    s32 work[2 * FX_BLOCK];
};

#define OF(f) __builtin_offsetof(struct dmo, f)
#define FROM(p, f) ((struct dmo *)((char *)(p) - OF(f)))

static const void *const unk_vt[], *const mo_vt[], *const ip_vt[], *const mp_vt[], *const mpi_vt[], *const fx_vt[],
                         *const fxr_vt[];

static LONG objects;                    /* for DllCanUnloadNow */

static void defaults(struct dmo *o)
{
    for (u32 i = 0; i < o->cls->np; i++)
        o->fx.p[i] = o->cls->p[i].def;
    o->fx.quality = DSFX_I3DL2REVERB_QUALITY_DEFAULT;
    o->fx.dirty = 1;
}

static struct dmo *dmo_new(int kind, IUnknown *outer)
{
    struct dmo *o = mem_alloc(sizeof *o);
    if (!o)
        return NULL;
    o->vt_unk = unk_vt;
    o->vt_mo = mo_vt;
    o->vt_ip = ip_vt;
    o->vt_mp = mp_vt;
    o->vt_mpi = mpi_vt;
    o->vt_fx = kind == FX_I3DL2 ? fxr_vt : fx_vt;
    o->outer = outer ? outer : (IUnknown *)&o->vt_unk;
    o->ref = 1;
    o->cls = &classes[kind];
    o->fx.kind = kind;
    InitializeCriticalSection(&o->cs);
    defaults(o);
    InterlockedIncrement(&objects);
    return o;
}

static void dmo_free(struct dmo *o)
{
    if (o->inbuf)
        o->inbuf->lpVtbl->Release(o->inbuf);
    fx_free(&o->fx);
    for (u32 i = 0; i < FX_MAXP; i++)
        mem_free(o->env[i].seg);
    DeleteCriticalSection(&o->cs);
    mem_free(o);
    InterlockedDecrement(&objects);
}

/* ------------------------------------------------- the inner IUnknown */

static HRESULT WINAPI u_qi(void *self, REFIID iid, void **out)
{
    struct dmo *o = FROM(self, vt_unk);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (same(iid, &IID_IUnknown_))
        *out = &o->vt_unk;
    else if (same(iid, &IID_IMediaObject))
        *out = &o->vt_mo;
    else if (same(iid, &IID_IMediaObjectInPlace))
        *out = &o->vt_ip;
    else if (same(iid, &IID_IMediaParams))
        *out = &o->vt_mp;
    else if (same(iid, &IID_IMediaParamInfo))
        *out = &o->vt_mpi;
    else if (same(iid, o->cls->iid))
        *out = &o->vt_fx;
    else
        return E_NOINTERFACE;
    ((IUnknown *)*out)->lpVtbl->AddRef((IUnknown *)*out);
    return S_OK;
}
static ULONG WINAPI u_addref(void *self) { return (ULONG)InterlockedIncrement(&FROM(self, vt_unk)->ref); }
static ULONG WINAPI u_release(void *self)
{
    struct dmo *o = FROM(self, vt_unk);
    LONG r = InterlockedDecrement(&o->ref);
    if (!r)
        dmo_free(o);
    return (ULONG)r;
}
static const void *const unk_vt[] = { u_qi, u_addref, u_release };

/* the other interfaces go to the outer object (ourselves when alone) */
#define DELEGATE(pre, field) \
    static HRESULT WINAPI pre##_qi(void *s, REFIID i, void **o) { IUnknown *u = FROM(s, field)->outer; return u->lpVtbl->QueryInterface(u, i, o); } \
    static ULONG WINAPI pre##_addref(void *s) { IUnknown *u = FROM(s, field)->outer; return u->lpVtbl->AddRef(u); } \
    static ULONG WINAPI pre##_release(void *s) { IUnknown *u = FROM(s, field)->outer; return u->lpVtbl->Release(u); }
DELEGATE(mo, vt_mo)
DELEGATE(ip, vt_ip)
DELEGATE(mp, vt_mp)
DELEGATE(mpi, vt_mpi)
DELEGATE(fx, vt_fx)

/* ------------------------------------------------------- media types */

/* the format of a media type both streams can have, or NULL */
static const WAVEFORMATEX *type_format(struct dmo *o, const DMO_MEDIA_TYPE *mt)
{
    if (!same(&mt->majortype, &MEDIATYPE_Audio_) || !same(&mt->formattype, &FORMAT_WaveFormatEx_) ||
        mt->cbFormat < 16 || !mt->pbFormat)
        return NULL;
    int fl = same(&mt->subtype, &MEDIASUBTYPE_IEEE_FLOAT_);
    if (!fl && !same(&mt->subtype, &MEDIASUBTYPE_PCM_))
        return NULL;
    const WAVEFORMATEX *f = (const WAVEFORMATEX *)mt->pbFormat;
    if (f->nChannels < 1 || f->nChannels > 2 || f->nSamplesPerSec < 1000 || f->nSamplesPerSec > 200000 ||
        f->nBlockAlign != f->nChannels * f->wBitsPerSample / 8)
        return NULL;
    /* the tag says the sample type; either subtype may come with it, as
     * programs set PCM's subtype for float formats too */
    if (f->wFormatTag == WAVE_FORMAT_PCM) {
        if (f->wBitsPerSample != 16 && f->wBitsPerSample != 8)
            return NULL;
        if (f->wBitsPerSample == 8 && o->cls->no8)
            return NULL;
    } else if (f->wFormatTag == 3) {    /* WAVE_FORMAT_IEEE_FLOAT */
        if (f->wBitsPerSample != 32)
            return NULL;
    } else
        return NULL;
    return f;
}

static int fmt_same(const WAVEFORMATEX *a, const WAVEFORMATEX *b)
{
    return a->wFormatTag == b->wFormatTag && a->nChannels == b->nChannels &&
           a->nSamplesPerSec == b->nSamplesPerSec && a->wBitsPerSample == b->wBitsPerSample;
}

/* both types set: the effect's state for the format */
static HRESULT ready(struct dmo *o)
{
    if (!o->have_in || !o->have_out)
        return DMO_E_TYPE_NOT_SET;
    if (o->fx.ready)
        return S_OK;
    o->fx.f.rate = o->in.nSamplesPerSec;
    o->fx.f.ch = o->in.nChannels;
    o->fx.f.bits = o->in.wBitsPerSample;
    o->fx.f.isfloat = o->in.wFormatTag == 3;
    return fx_alloc(&o->fx) ? S_OK : E_OUTOFMEMORY;
}

static void *(WINAPI *task_alloc)(SIZE_T);
static void ole_load(void)
{
    if (!task_alloc)
        task_alloc = (void *)GetProcAddress(LoadLibraryA("OLE32.DLL"), "CoTaskMemAlloc");
}

/* a type to give back: the format, if any, in CoTaskMemAlloc memory */
static HRESULT give_type(DMO_MEDIA_TYPE *mt, const WAVEFORMATEX *f, int fl)
{
    memset(mt, 0, sizeof *mt);
    mt->majortype = MEDIATYPE_Audio_;
    mt->subtype = fl ? MEDIASUBTYPE_IEEE_FLOAT_ : MEDIASUBTYPE_PCM_;
    mt->bFixedSizeSamples = TRUE;
    if (!f)
        return S_OK;
    mt->formattype = FORMAT_WaveFormatEx_;
    mt->lSampleSize = f->nBlockAlign;
    ole_load();
    mt->pbFormat = task_alloc ? task_alloc(sizeof(WAVEFORMATEX)) : NULL;
    if (!mt->pbFormat)
        return E_OUTOFMEMORY;
    memcpy(mt->pbFormat, f, sizeof(WAVEFORMATEX));
    ((WAVEFORMATEX *)mt->pbFormat)->cbSize = 0;
    mt->cbFormat = sizeof(WAVEFORMATEX);
    return S_OK;
}

/* ---------------------------------------------------- processing */

static inline s32 clip16(s32 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* a time as the envelopes see it: the stream time given, else ours */
static void apply_env(struct dmo *o, LONGLONG t);

/* the effect over n bytes in place; t: the time of the first sample */
static void process(struct dmo *o, BYTE *data, DWORD bytes, LONGLONG t, int zero)
{
    u32 frame = o->in.nBlockAlign, ch = o->fx.f.ch, frames = bytes / frame;
    u32 rate = o->fx.f.rate;
    while (frames) {
        u32 n = 2 * FX_BLOCK / ch;      /* what o->work holds */
        if (n > frames)
            n = frames;
        if (o->has_env)
            apply_env(o, t);
        s32 *w = o->work;
        u32 k = n * ch;
        if (zero)
            memset(w, 0, k * sizeof(s32));
        else if (o->fx.f.isfloat) {
            const float *s = (const float *)data;
            for (u32 i = 0; i < k; i++) {
                float v = s[i] * 32768.0f;
                w[i] = v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (s32)v;
            }
        } else if (o->fx.f.bits == 16) {
            const s16 *s = (const s16 *)data;
            for (u32 i = 0; i < k; i++)
                w[i] = s[i];
        } else
            for (u32 i = 0; i < k; i++)
                w[i] = ((s32)data[i] - 128) << 8;
        fx_run(&o->fx, w, n);
        if (o->fx.f.isfloat) {
            float *d = (float *)data;
            for (u32 i = 0; i < k; i++)
                d[i] = (float)clip16(w[i]) * (1.0f / 32768);
        } else if (o->fx.f.bits == 16) {
            s16 *d = (s16 *)data;
            for (u32 i = 0; i < k; i++)
                d[i] = (s16)clip16(w[i]);
        } else
            for (u32 i = 0; i < k; i++)
                data[i] = (BYTE)((clip16(w[i]) >> 8) + 128);
        data += n * frame;
        frames -= n;
        t += (LONGLONG)n * 10000000 / rate;
    }
    o->clock = t;
}

/* ------------------------------------------------------ IMediaObject */

#define MO(p) FROM(p, vt_mo)

static HRESULT WINAPI mo_streams(void *s, DWORD *in, DWORD *out)
{
    if (!in || !out)
        return E_POINTER;
    *in = *out = 1;
    return S_OK;
}
static HRESULT WINAPI mo_instreaminfo(void *s, DWORD i, DWORD *f)
{
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!f)
        return E_POINTER;
    *f = DMO_INPUT_STREAMF_WHOLE_SAMPLES | DMO_INPUT_STREAMF_FIXED_SAMPLE_SIZE;
    return S_OK;
}
static HRESULT WINAPI mo_outstreaminfo(void *s, DWORD i, DWORD *f)
{
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!f)
        return E_POINTER;
    *f = DMO_OUTPUT_STREAMF_WHOLE_SAMPLES | DMO_OUTPUT_STREAMF_FIXED_SAMPLE_SIZE;
    return S_OK;
}
/* the types we take, in order: PCM, float (no format: any rate and size) */
static HRESULT WINAPI mo_intype(void *s, DWORD i, DWORD t, DMO_MEDIA_TYPE *mt)
{
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (t > 1)
        return DMO_E_NO_MORE_ITEMS;
    return mt ? give_type(mt, NULL, t == 1) : S_OK;
}
static HRESULT WINAPI mo_outtype(void *s, DWORD i, DWORD t, DMO_MEDIA_TYPE *mt)
{
    struct dmo *o = MO(s);
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!o->have_in)                    /* the output is the input's type */
        return mo_intype(s, i, t, mt);
    if (t)
        return DMO_E_NO_MORE_ITEMS;
    return mt ? give_type(mt, &o->in, o->in.wFormatTag == 3) : S_OK;
}
static HRESULT WINAPI mo_setin(void *s, DWORD i, const DMO_MEDIA_TYPE *mt, DWORD fl)
{
    struct dmo *o = MO(s);
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (fl & DMO_SET_TYPEF_CLEAR) {
        EnterCriticalSection(&o->cs);
        o->have_in = 0;
        fx_free(&o->fx);
        LeaveCriticalSection(&o->cs);
        return S_OK;
    }
    if (!mt)
        return E_POINTER;
    const WAVEFORMATEX *f = type_format(o, mt);
    if (!f)
        return DMO_E_TYPE_NOT_ACCEPTED;
    if (fl & DMO_SET_TYPEF_TEST_ONLY)
        return S_OK;
    EnterCriticalSection(&o->cs);
    if (!o->have_in || !fmt_same(&o->in, f))
        fx_free(&o->fx);
    memcpy(&o->in, f, 16);
    o->in.cbSize = 0;
    o->have_in = 1;
    if (o->have_out && !fmt_same(&o->in, &o->out))
        o->have_out = 0;
    LeaveCriticalSection(&o->cs);
    return S_OK;
}
static HRESULT WINAPI mo_setout(void *s, DWORD i, const DMO_MEDIA_TYPE *mt, DWORD fl)
{
    struct dmo *o = MO(s);
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (fl & DMO_SET_TYPEF_CLEAR) {
        o->have_out = 0;
        return S_OK;
    }
    if (!mt)
        return E_POINTER;
    const WAVEFORMATEX *f = type_format(o, mt);
    if (!f || (o->have_in && !fmt_same(&o->in, f)))
        return DMO_E_TYPE_NOT_ACCEPTED;
    if (!o->have_in)
        return DMO_E_TYPE_NOT_SET;
    if (fl & DMO_SET_TYPEF_TEST_ONLY)
        return S_OK;
    memcpy(&o->out, f, 16);
    o->out.cbSize = 0;
    o->have_out = 1;
    return S_OK;
}
static HRESULT WINAPI mo_curin(void *s, DWORD i, DMO_MEDIA_TYPE *mt)
{
    struct dmo *o = MO(s);
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!o->have_in)
        return DMO_E_TYPE_NOT_SET;
    return mt ? give_type(mt, &o->in, o->in.wFormatTag == 3) : E_POINTER;
}
static HRESULT WINAPI mo_curout(void *s, DWORD i, DMO_MEDIA_TYPE *mt)
{
    struct dmo *o = MO(s);
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!o->have_out)
        return DMO_E_TYPE_NOT_SET;
    return mt ? give_type(mt, &o->out, o->out.wFormatTag == 3) : E_POINTER;
}
static HRESULT WINAPI mo_insize(void *s, DWORD i, DWORD *size, DWORD *ahead, DWORD *align)
{
    struct dmo *o = MO(s);
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!size || !ahead || !align)
        return E_POINTER;
    if (!o->have_in)
        return DMO_E_TYPE_NOT_SET;
    *size = o->in.nBlockAlign;
    *ahead = 0;
    *align = 1;
    return S_OK;
}
static HRESULT WINAPI mo_outsize(void *s, DWORD i, DWORD *size, DWORD *align)
{
    struct dmo *o = MO(s);
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!size || !align)
        return E_POINTER;
    if (!o->have_out)
        return DMO_E_TYPE_NOT_SET;
    *size = o->out.nBlockAlign;
    *align = 1;
    return S_OK;
}
static HRESULT WINAPI mo_getlat(void *s, DWORD i, REFERENCE_TIME *t) { return E_NOTIMPL; }
static HRESULT WINAPI mo_setlat(void *s, DWORD i, REFERENCE_TIME t) { return E_NOTIMPL; }
static void drop_input(struct dmo *o)
{
    if (o->inbuf)
        o->inbuf->lpVtbl->Release(o->inbuf);
    o->inbuf = NULL;
    o->inlen = 0;
}
static HRESULT WINAPI mo_flush(void *s)
{
    struct dmo *o = MO(s);
    EnterCriticalSection(&o->cs);
    drop_input(o);
    fx_reset(&o->fx);
    o->clock = 0;
    LeaveCriticalSection(&o->cs);
    return S_OK;
}
/* a break in the stream: what follows does not go on from what came
 * before, so the delay lines and filters start from silence (our choice) */
static HRESULT WINAPI mo_discont(void *s, DWORD i)
{
    struct dmo *o = MO(s);
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!o->have_in || !o->have_out)
        return DMO_E_TYPE_NOT_SET;
    EnterCriticalSection(&o->cs);
    fx_reset(&o->fx);
    LeaveCriticalSection(&o->cs);
    return S_OK;
}
static HRESULT WINAPI mo_alloc(void *s)
{
    struct dmo *o = MO(s);
    EnterCriticalSection(&o->cs);
    HRESULT r = ready(o);
    LeaveCriticalSection(&o->cs);
    return r;
}
static HRESULT WINAPI mo_free(void *s)
{
    struct dmo *o = MO(s);
    EnterCriticalSection(&o->cs);
    drop_input(o);
    fx_free(&o->fx);
    LeaveCriticalSection(&o->cs);
    return S_OK;
}
static HRESULT WINAPI mo_instatus(void *s, DWORD i, DWORD *f)
{
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!f)
        return E_POINTER;
    *f = MO(s)->inbuf ? 0 : DMO_INPUT_STATUSF_ACCEPT_DATA;
    return S_OK;
}
static HRESULT WINAPI mo_input(void *s, DWORD i, IMediaBuffer *b, DWORD fl, REFERENCE_TIME t, REFERENCE_TIME len)
{
    struct dmo *o = MO(s);
    if (i)
        return DMO_E_INVALIDSTREAMINDEX;
    if (!b)
        return E_POINTER;
    EnterCriticalSection(&o->cs);
    HRESULT r = ready(o);
    if (r == S_OK && o->inbuf)
        r = DMO_E_NOTACCEPTING;
    BYTE *data;
    DWORD n;
    if (r == S_OK)
        r = b->lpVtbl->GetBufferAndLength(b, &data, &n);
    if (r == S_OK) {
        b->lpVtbl->AddRef(b);
        o->inbuf = b;
        o->indata = data;
        o->inlen = n / o->in.nBlockAlign * o->in.nBlockAlign;
        o->inflags = fl & DMO_INPUT_DATA_BUFFERF_TIME;
        o->intime = t;
        if (!o->inlen)                  /* nothing in it: it is done at once */
            drop_input(o);
    }
    LeaveCriticalSection(&o->cs);
    return r;
}
static HRESULT WINAPI mo_output(void *s, DWORD fl, DWORD count, DMO_OUTPUT_DATA_BUFFER *bufs, DWORD *status)
{
    struct dmo *o = MO(s);
    if (!bufs || !status)
        return E_POINTER;
    if (count != 1)
        return E_INVALIDARG;
    *status = 0;
    bufs[0].dwStatus = 0;
    EnterCriticalSection(&o->cs);
    HRESULT r = S_OK;
    if (!o->inbuf) {
        r = S_FALSE;
        goto out;
    }
    if (!bufs[0].pBuffer) {             /* the caller drops this output */
        if (fl & DMO_PROCESS_OUTPUT_DISCARD_WHEN_NO_BUFFER)
            drop_input(o);
        goto out;
    }
    IMediaBuffer *ob = bufs[0].pBuffer;
    BYTE *d;
    DWORD have, max;
    if ((r = ob->lpVtbl->GetBufferAndLength(ob, &d, &have)) != S_OK ||
        (r = ob->lpVtbl->GetMaxLength(ob, &max)) != S_OK)
        goto out;
    DWORD room = (max - have) / o->in.nBlockAlign * o->in.nBlockAlign, n = o->inlen < room ? o->inlen : room;
    LONGLONG t = o->inflags ? o->intime : o->clock;
    memcpy(d + have, o->indata, n);
    process(o, d + have, n, t, 0);
    ob->lpVtbl->SetLength(ob, have + n);
    if (o->inflags) {
        bufs[0].dwStatus |= DMO_OUTPUT_DATA_BUFFERF_TIME;
        bufs[0].rtTimestamp = t;
        o->intime = o->clock;
    }
    o->indata += n;
    o->inlen -= n;
    if (o->inlen)
        bufs[0].dwStatus |= DMO_OUTPUT_DATA_BUFFERF_INCOMPLETE;
    else
        drop_input(o);
out:
    LeaveCriticalSection(&o->cs);
    return r;
}
static HRESULT WINAPI mo_lock(void *s, LONG l)
{
    struct dmo *o = MO(s);
    if (l)
        EnterCriticalSection(&o->cs);
    else
        LeaveCriticalSection(&o->cs);
    return S_OK;
}
static const void *const mo_vt[] = {
    mo_qi, mo_addref, mo_release, mo_streams, mo_instreaminfo, mo_outstreaminfo, mo_intype, mo_outtype,
    mo_setin, mo_setout, mo_curin, mo_curout, mo_insize, mo_outsize, mo_getlat, mo_setlat, mo_flush,
    mo_discont, mo_alloc, mo_free, mo_instatus, mo_input, mo_output, mo_lock,
};

/* ------------------------------------------------ IMediaObjectInPlace */

#define IP(p) FROM(p, vt_ip)

static HRESULT WINAPI ip_process(void *s, ULONG size, BYTE *data, REFERENCE_TIME t, DWORD fl)
{
    struct dmo *o = IP(s);
    if (!data && size)
        return E_POINTER;
    EnterCriticalSection(&o->cs);
    HRESULT r = ready(o);
    if (r == S_OK)
        process(o, data, size, t ? t : o->clock, (fl & DMO_INPLACE_ZERO) != 0);
    LeaveCriticalSection(&o->cs);
    return r;
}
static HRESULT WINAPI ip_clone(void *s, IMediaObjectInPlace **out)
{
    struct dmo *o = IP(s);
    if (!out)
        return E_POINTER;
    *out = NULL;
    struct dmo *c = dmo_new(o->fx.kind, NULL);
    if (!c)
        return E_OUTOFMEMORY;
    EnterCriticalSection(&o->cs);
    memcpy(c->fx.p, o->fx.p, sizeof c->fx.p);
    c->fx.quality = o->fx.quality;
    c->preset = o->preset;
    c->in = o->in;
    c->out = o->out;
    c->have_in = o->have_in;
    c->have_out = o->have_out;
    LeaveCriticalSection(&o->cs);
    *out = (IMediaObjectInPlace *)&c->vt_ip;
    return S_OK;
}
static HRESULT WINAPI ip_latency(void *s, REFERENCE_TIME *t)
{
    if (!t)
        return E_POINTER;
    *t = 0;
    return S_OK;
}
static const void *const ip_vt[] = { ip_qi, ip_addref, ip_release, ip_process, ip_clone, ip_latency };

/* --------------------------------------------- parameters by index */

static int value_ok(const struct param *p, float v)
{
    return v >= p->min && v <= p->max;
}

/* the value at time t of an envelope segment */
static float seg_value(const MP_ENVELOPE_SEGMENT *g, LONGLONG t)
{
    if (t >= g->rtEnd || g->rtEnd <= g->rtStart)
        return g->valEnd;
    float x = (float)(t - g->rtStart) / (float)(g->rtEnd - g->rtStart), a = g->valStart, b = g->valEnd;
    switch (g->iCurve) {
    case MP_CURVE_JUMP: return b;
    case MP_CURVE_SQUARE: return a + (b - a) * x * x;
    case MP_CURVE_INVSQUARE: return a + (b - a) * (1 - (1 - x) * (1 - x));
    case MP_CURVE_SINE: return a + (b - a) * (1 - fx_cos(x * FX_PI)) / 2;
    default: return a + (b - a) * x;
    }
}

static void apply_env(struct dmo *o, LONGLONG t)
{
    for (u32 i = 0; i < o->cls->np; i++) {
        struct env *e = &o->env[i];
        const MP_ENVELOPE_SEGMENT *cur = NULL;
        for (u32 k = 0; k < e->n && e->seg[k].rtStart <= t; k++)
            cur = &e->seg[k];
        if (!cur)
            continue;
        float v = seg_value(cur, t);
        if (o->cls->p[i].mp != MPT_FLOAT)
            v = (float)(LONG)(v + (v >= 0 ? 0.5f : -0.5f));
        if (v < o->cls->p[i].min)
            v = o->cls->p[i].min;
        if (v > o->cls->p[i].max)
            v = o->cls->p[i].max;
        if (v != o->fx.p[i]) {
            o->fx.p[i] = v;
            o->fx.dirty = 1;
        }
    }
}

#define MP(p) FROM(p, vt_mp)

static HRESULT WINAPI mp_addenv(void *s, DWORD i, DWORD n, MP_ENVELOPE_SEGMENT *seg)
{
    struct dmo *o = MP(s);
    if (i >= o->cls->np)
        return E_INVALIDARG;
    if (n && !seg)
        return E_POINTER;
    for (u32 k = 0; k < n; k++)
        if (!value_ok(&o->cls->p[i], seg[k].valStart) || !value_ok(&o->cls->p[i], seg[k].valEnd) ||
            seg[k].rtEnd < seg[k].rtStart)
            return E_INVALIDARG;
    EnterCriticalSection(&o->cs);
    struct env *e = &o->env[i];
    HRESULT r = S_OK;
    if (e->n + n > e->cap) {
        u32 cap = (e->n + n) * 2;
        MP_ENVELOPE_SEGMENT *ns = mem_alloc(cap * sizeof *ns);
        if (!ns) {
            r = E_OUTOFMEMORY;
            goto out;
        }
        if (e->n)
            memcpy(ns, e->seg, e->n * sizeof *ns);
        mem_free(e->seg);
        e->seg = ns;
        e->cap = cap;
    }
    for (u32 k = 0; k < n; k++) {       /* kept in order of start time */
        u32 at = e->n;
        while (at && e->seg[at - 1].rtStart > seg[k].rtStart)
            at--;
        memmove(&e->seg[at + 1], &e->seg[at], (e->n - at) * sizeof *e->seg);
        e->seg[at] = seg[k];
        e->n++;
    }
    o->has_env = 1;
out:
    LeaveCriticalSection(&o->cs);
    return r;
}
static HRESULT WINAPI mp_flushenv(void *s, DWORD i, REFERENCE_TIME a, REFERENCE_TIME b)
{
    struct dmo *o = MP(s);
    u32 from = i, to = i + 1;
    if (i == 0xFFFFFFFFu)                /* every parameter */
        from = 0, to = o->cls->np;
    else if (i >= o->cls->np)
        return E_INVALIDARG;
    EnterCriticalSection(&o->cs);
    for (u32 p = from; p < to; p++) {
        struct env *e = &o->env[p];
        u32 k = 0;
        for (u32 j = 0; j < e->n; j++)
            if (e->seg[j].rtEnd < a || e->seg[j].rtStart > b)
                e->seg[k++] = e->seg[j];
        e->n = k;
    }
    LeaveCriticalSection(&o->cs);
    return S_OK;
}
static HRESULT WINAPI mp_get(void *s, DWORD i, MP_DATA *v)
{
    struct dmo *o = MP(s);
    if (!v)
        return E_POINTER;
    if (i >= o->cls->np)
        return E_INVALIDARG;
    *v = o->fx.p[i];
    return S_OK;
}
static HRESULT WINAPI mp_set(void *s, DWORD i, MP_DATA v)
{
    struct dmo *o = MP(s);
    if (i >= o->cls->np || !value_ok(&o->cls->p[i], v))
        return E_INVALIDARG;
    EnterCriticalSection(&o->cs);
    o->fx.p[i] = v;
    o->fx.dirty = 1;
    LeaveCriticalSection(&o->cs);
    return S_OK;
}
static HRESULT WINAPI mp_timefmt(void *s, GUID g, MP_TIMEDATA d)
{
    return same(&g, &GUID_TIME_REFERENCE_) ? S_OK : E_INVALIDARG;
}
static const void *const mp_vt[] = { mp_qi, mp_addref, mp_release, mp_addenv, mp_flushenv, mp_get, mp_set, mp_timefmt };

#define MPI(p) FROM(p, vt_mpi)

static HRESULT WINAPI mpi_count(void *s, DWORD *n)
{
    if (!n)
        return E_POINTER;
    *n = MPI(s)->cls->np;
    return S_OK;
}
static void wcopy(WCHAR *d, const WCHAR *s, u32 n)
{
    u32 i = 0;
    for (; s && s[i] && i + 1 < n; i++)
        d[i] = s[i];
    d[i] = 0;
}
static HRESULT WINAPI mpi_info(void *s, DWORD i, MP_PARAMINFO *pi)
{
    struct dmo *o = MPI(s);
    if (!pi)
        return E_POINTER;
    if (i >= o->cls->np)
        return E_INVALIDARG;
    const struct param *p = &o->cls->p[i];
    pi->mpType = p->mp;
    pi->mopCaps = MP_CAPS_CURVE_JUMP | MP_CAPS_CURVE_LINEAR | MP_CAPS_CURVE_SQUARE | MP_CAPS_CURVE_INVSQUARE |
                  MP_CAPS_CURVE_SINE;
    pi->mpdMinValue = p->min;
    pi->mpdMaxValue = p->max;
    pi->mpdNeutralValue = p->def;
    wcopy(pi->szUnitText, p->unit, 32);
    wcopy(pi->szLabel, p->label, 32);
    return S_OK;
}
/* the label, the unit and the names of an enum's values, each ending
 * with 0, then another 0 */
static HRESULT WINAPI mpi_text(void *s, DWORD i, WCHAR **out)
{
    struct dmo *o = MPI(s);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (i >= o->cls->np)
        return E_INVALIDARG;
    const struct param *p = &o->cls->p[i];
    u32 n = wlen(p->label) + 1 + wlen(p->unit) + 1 + 1, e = 0;
    if (p->enums)
        while (p->enums[e])
            e += wlen(p->enums + e) + 1;
    n += e;
    ole_load();
    WCHAR *t = task_alloc ? task_alloc(n * sizeof(WCHAR)) : NULL;
    if (!t)
        return E_OUTOFMEMORY;
    u32 k = 0;
    for (const WCHAR *x = p->label; *x; x++)
        t[k++] = *x;
    t[k++] = 0;
    for (const WCHAR *x = p->unit; *x; x++)
        t[k++] = *x;
    t[k++] = 0;
    for (u32 j = 0; j < e; j++)
        t[k++] = p->enums[j];
    t[k] = 0;
    *out = t;
    return S_OK;
}
static HRESULT WINAPI mpi_ntime(void *s, DWORD *n)
{
    if (!n)
        return E_POINTER;
    *n = 1;
    return S_OK;
}
static HRESULT WINAPI mpi_time(void *s, DWORD i, GUID *g)
{
    if (!g)
        return E_POINTER;
    if (i)
        return E_INVALIDARG;
    *g = GUID_TIME_REFERENCE_;
    return S_OK;
}
static HRESULT WINAPI mpi_curtime(void *s, GUID *g, MP_TIMEDATA *d)
{
    if (!g || !d)
        return E_POINTER;
    *g = GUID_TIME_REFERENCE_;
    *d = 0;
    return S_OK;
}
static const void *const mpi_vt[] = { mpi_qi, mpi_addref, mpi_release, mpi_count, mpi_info, mpi_text, mpi_ntime,
                                      mpi_time, mpi_curtime };

/* ----------------------------------------------- IDirectSoundFX* */

#define FXO(p) FROM(p, vt_fx)

/* the DSFX structure's fields, in order, are 4 bytes each */
static HRESULT WINAPI fx_setall(void *s, const void *v)
{
    struct dmo *o = FXO(s);
    if (!v)
        return E_POINTER;
    float nv[FX_MAXP];
    for (u32 i = 0; i < o->cls->np; i++) {
        const struct param *p = &o->cls->p[i];
        const u8 *f = (const u8 *)v + 4 * i;
        nv[i] = p->st == T_FLOAT ? *(const float *)f : p->st == T_LONG ? (float)*(const LONG *)f
                                                                     : (float)*(const DWORD *)f;
        if (p->st == T_DWORD && *(const DWORD *)f > 0x7FFFFFFFu)
            return E_INVALIDARG;
        if (!value_ok(p, nv[i]))
            return E_INVALIDARG;
    }
    EnterCriticalSection(&o->cs);
    memcpy(o->fx.p, nv, o->cls->np * sizeof(float));
    o->fx.dirty = 1;
    LeaveCriticalSection(&o->cs);
    return S_OK;
}
static HRESULT WINAPI fx_getall(void *s, void *v)
{
    struct dmo *o = FXO(s);
    if (!v)
        return E_POINTER;
    for (u32 i = 0; i < o->cls->np; i++) {
        u8 *f = (u8 *)v + 4 * i;
        float x = o->fx.p[i];
        switch (o->cls->p[i].st) {
        case T_FLOAT: *(float *)f = x; break;
        case T_LONG: *(LONG *)f = (LONG)x; break;
        default: *(DWORD *)f = (DWORD)x; break;
        }
    }
    return S_OK;
}
static HRESULT WINAPI fx_setpreset(void *s, DWORD n)
{
    struct dmo *o = FXO(s);
    if (n >= NPRESETS)
        return E_INVALIDARG;
    HRESULT r = fx_setall(s, &presets[n]);
    if (r == S_OK)
        o->preset = n;
    return r;
}
static HRESULT WINAPI fx_getpreset(void *s, DWORD *n)
{
    if (!n)
        return E_POINTER;
    *n = FXO(s)->preset;
    return S_OK;
}
static HRESULT WINAPI fx_setquality(void *s, LONG q)
{
    struct dmo *o = FXO(s);
    if (q < DSFX_I3DL2REVERB_QUALITY_MIN || q > DSFX_I3DL2REVERB_QUALITY_MAX)
        return E_INVALIDARG;
    EnterCriticalSection(&o->cs);
    o->fx.quality = q;
    o->fx.dirty = 1;
    LeaveCriticalSection(&o->cs);
    return S_OK;
}
static HRESULT WINAPI fx_getquality(void *s, LONG *q)
{
    if (!q)
        return E_POINTER;
    *q = FXO(s)->fx.quality;
    return S_OK;
}
static const void *const fx_vt[] = { fx_qi, fx_addref, fx_release, fx_setall, fx_getall };
static const void *const fxr_vt[] = { fx_qi, fx_addref, fx_release, fx_setall, fx_getall,
                                      fx_setpreset, fx_getpreset, fx_setquality, fx_getquality };

/* ======================================================= class factory */

struct factory { const void *const *vt; int kind; };

static HRESULT WINAPI f_qi(void *self, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    if (same(iid, &IID_IUnknown_) || same(iid, &IID_IClassFactory_)) {
        *out = self;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI f_addref(void *self) { return 2; }
static ULONG WINAPI f_release(void *self) { return 1; }
static HRESULT WINAPI f_create(void *self, IUnknown *outer, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (outer && !same(iid, &IID_IUnknown_))   /* an aggregate asks for the inner IUnknown */
        return E_NOINTERFACE;
    struct dmo *o = dmo_new(((struct factory *)self)->kind, outer);
    if (!o)
        return E_OUTOFMEMORY;
    HRESULT r = u_qi(&o->vt_unk, iid, out);
    u_release(&o->vt_unk);
    return r;
}
static HRESULT WINAPI f_lock(void *self, BOOL l)
{
    if (l)
        InterlockedIncrement(&objects);
    else
        InterlockedDecrement(&objects);
    return S_OK;
}
static const void *const fac_vt[] = { f_qi, f_addref, f_release, f_create, f_lock };
static struct factory factories[FX_COUNT];

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID iid, LPVOID *out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    for (int k = 0; k < FX_COUNT; k++)
        if (same(c, classes[k].clsid)) {
            factories[k].vt = fac_vt;
            factories[k].kind = k;
            return f_qi(&factories[k], iid, out);
        }
    return CLASS_E_CLASSNOTAVAILABLE;
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return objects ? S_FALSE : S_OK; }

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

/* DSTEST's measure of an effect (exported): `ms` of 16-bit sound at
 * `rate` with `ch` channels through effect `kind` (FX_* order: gargle,
 * chorus, flanger, echo, distortion, compressor, parametric EQ, I3DL2
 * reverb, Waves reverb) with its default parameters, as DirectSound runs
 * it (IMediaObjectInPlace::Process on pieces of 10 ms). Returns the
 * microseconds it took, or 0FFFFFFFFh; *changed gets 1 if the sound that
 * came out differs from what went in. */
EXPORT DWORD WINAPI W98RW_FxBench(DWORD kind, DWORD rate, DWORD ch, DWORD ms, LPDWORD changed)
{
    if (kind >= FX_COUNT || ch < 1 || ch > 2 || rate < 1000 || rate > 200000)
        return 0xFFFFFFFFu;
    struct dmo *o = dmo_new((int)kind, NULL);
    if (!o)
        return 0xFFFFFFFFu;
    WAVEFORMATEX *f = &o->in;
    f->wFormatTag = WAVE_FORMAT_PCM;
    f->nChannels = (WORD)ch;
    f->nSamplesPerSec = rate;
    f->wBitsPerSample = 16;
    f->nBlockAlign = (WORD)(2 * ch);
    f->nAvgBytesPerSec = rate * 2 * ch;
    o->out = *f;
    o->have_in = o->have_out = 1;
    if (kind == FX_PARAMEQ) {           /* its default gain of 0 dB changes nothing */
        o->fx.p[2] = 6.0f;
        o->fx.dirty = 1;
    }
    u32 piece = rate / 100, bytes = piece * 2 * ch;
    s16 *buf = mem_alloc(bytes), *ref = mem_alloc(bytes);
    DWORD us = 0xFFFFFFFFu;
    if (buf && ref && ready(o) == S_OK) {
        u32 seed = 1, ph = 0, diff = 0;
        LARGE_INTEGER fq, t0, t1;
        QueryPerformanceFrequency(&fq);
        LONGLONG spent = 0;
        for (u32 done = 0; done < rate * ms / 1000; done += piece) {
            for (u32 i = 0; i < piece * ch; i++) {   /* a 440 Hz square-ish tone and noise */
                seed = seed * 1103515245u + 12345u;
                ph += 440 * 65536 / rate / ch;
                buf[i] = (s16)(((ph & 0x8000) ? 6000 : -6000) + (s32)((seed >> 16) & 0x7FF) - 1024);
            }
            memcpy(ref, buf, bytes);
            QueryPerformanceCounter(&t0);
            process(o, (BYTE *)buf, bytes, 0, 0);
            QueryPerformanceCounter(&t1);
            spent += t1.QuadPart - t0.QuadPart;
            diff |= memcmp(buf, ref, bytes) != 0;
        }
        us = (DWORD)((u64)spent * 1000000 / (u64)fq.QuadPart);
        if (changed)
            *changed = diff;
    }
    mem_free(buf);
    mem_free(ref);
    u_release(&o->vt_unk);
    return us;
}
