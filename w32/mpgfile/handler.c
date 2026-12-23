/* MPGFILE.DLL's COM side: the AVIFile file handler for MPEG-1 (IAVIFile
 * with IPersistFile, IAVIStream for the video and the sound, IGetFrame on
 * the video stream), its class factory and its registration: the class
 * under HKCR\CLSID and the extensions under HKCR\AVIFile\Extensions,
 * where AVIFIL32 looks for the handler of a file that is not RIFF AVI.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mpg.h"

/* {D23571A7-C75B-409A-BDFE-AF85A5C0EE9A}: our class */
static const GUID CLSID_MPGFile = { 0xd23571a7, 0xc75b, 0x409a, { 0xbd, 0xfe, 0xaf, 0x85, 0xa5, 0xc0, 0xee, 0x9a } };
static const GUID IID_IUnknown_ = { 0x00000000, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IClassFactory_ = { 0x00000001, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IPersistFile_ = { 0x0000010b, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IAVIFile_ = { 0x00020020, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IAVIStream_ = { 0x00020021, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IGetFrame_ = { 0x00020023, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };

static HINSTANCE module;
static LONG objects;
static int same(REFIID a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }

/* ------------------------------------------------------------ objects */

struct stream;
struct handler {
    IAVIFileVtbl *vt;
    IPersistFileVtbl *pvt;
    LONG ref;
    struct mfile *f;                    /* NULL until Load */
    WCHAR name[MAX_PATH];
    struct stream *vs, *as;
};

struct stream {
    IAVIStreamVtbl *vt;
    IGetFrameVtbl *gvt;
    LONG ref;
    struct handler *h;
    int video;
    /* IGetFrame */
    BITMAPINFOHEADER *out;              /* the packed DIB GetFrame gives */
    int out_bpp;
    u8 *rgb;                            /* a 24-bit frame */
};

#define H_OF_P(p) ((struct handler *)((u8 *)(p) - (u32)(&((struct handler *)0)->pvt)))
#define S_OF_G(p) ((struct stream *)((u8 *)(p) - (u32)(&((struct stream *)0)->gvt)))

void mfile_close(struct mfile *f)
{
    if (!f)
        return;
    if (f->h != INVALID_HANDLE_VALUE)
        CloseHandle(f->h);
    video_free(&f->v);
    mem_free(f->a.at);
    mem_free(f->ves.pc);
    mem_free(f->aes.pc);
    DeleteCriticalSection(&f->cs);
    mem_free(f);
}

static u32 frame_bytes(const struct video *v) { return (((u32)v->w * 3 + 3) & ~3u) * (u32)v->h; }

/* ------------------------------------------------------------ IAVIStream */

static HRESULT WINAPI s_qi(IAVIStream *i, REFIID id, void **out)
{
    struct stream *s = (struct stream *)i;
    if (!out)
        return E_POINTER;
    if (same(id, &IID_IUnknown_) || same(id, &IID_IAVIStream_))
        *out = s;
    else if (s->video && same(id, &IID_IGetFrame_))
        *out = &s->gvt;
    else
        return *out = NULL, E_NOINTERFACE;
    InterlockedIncrement(&s->ref);
    return S_OK;
}

static ULONG WINAPI s_addref(IAVIStream *i) { return (ULONG)InterlockedIncrement(&((struct stream *)i)->ref); }

static ULONG WINAPI f_release(IAVIFile *i);
static ULONG WINAPI s_release(IAVIStream *i)
{
    struct stream *s = (struct stream *)i;
    LONG r = InterlockedDecrement(&s->ref);
    if (!r) {
        if (s->video)
            s->h->vs = NULL;
        else
            s->h->as = NULL;
        mem_free(s->out);
        mem_free(s->rgb);
        f_release((IAVIFile *)s->h);
        mem_free(s);
    }
    return (ULONG)r;
}

static HRESULT WINAPI s_create(IAVIStream *i, LPARAM a, LPARAM b) { return AVIERR_UNSUPPORTED; }

static void wname(WCHAR *d, const char *s)
{
    while ((*d++ = (WCHAR)(u8)*s++))
        ;
}

static HRESULT WINAPI s_info(IAVIStream *i, AVISTREAMINFOW *si, LONG size)
{
    struct stream *s = (struct stream *)i;
    struct mfile *f = s->h->f;
    if (!si)
        return AVIERR_BADPARAM;
    AVISTREAMINFOW o;
    memset(&o, 0, sizeof o);
    if (s->video) {
        o.fccType = streamtypeVIDEO;
        o.fccHandler = mmioFOURCC('D', 'I', 'B', ' ');
        o.dwScale = f->v.scale;
        o.dwRate = f->v.rate;
        o.dwLength = f->v.nframes;
        o.dwSuggestedBufferSize = frame_bytes(&f->v);
        o.dwQuality = (DWORD)-1;
        o.rcFrame.right = f->v.w;
        o.rcFrame.bottom = f->v.h;
        wname(o.szName, "MPEG-1 video");
    } else {
        DWORD align = (DWORD)f->a.channels * 2;
        o.fccType = streamtypeAUDIO;
        o.dwScale = align;
        o.dwRate = (DWORD)f->a.rate * align;
        o.dwSampleSize = align;
        o.dwLength = f->a.frames * 1152;
        o.dwSuggestedBufferSize = 1152 * align;
        o.dwQuality = (DWORD)-1;
        wname(o.szName, "MPEG-1 audio");
    }
    memcpy(si, &o, (u32)imin(size, (int)sizeof o));
    return AVIERR_OK;
}

static LONG WINAPI s_find(IAVIStream *i, LONG pos, LONG flags)
{
    struct stream *s = (struct stream *)i;
    struct mfile *f = s->h->f;
    LONG len = s->video ? (LONG)f->v.nframes : (LONG)(f->a.frames * 1152);
    if (flags & FIND_FORMAT)
        return (flags & FIND_PREV) && pos >= 0 ? 0 : -1;
    if (pos < 0 || pos >= len) {
        if ((flags & FIND_PREV) && pos >= len && len)
            return len - 1;
        return -1;
    }
    return pos;                         /* every frame is a key frame to the reader */
}

static HRESULT WINAPI s_readformat(IAVIStream *i, LONG pos, LPVOID fmt, LONG *size)
{
    struct stream *s = (struct stream *)i;
    struct mfile *f = s->h->f;
    if (!size)
        return AVIERR_BADPARAM;
    LONG need = s->video ? (LONG)sizeof(BITMAPINFOHEADER) : (LONG)sizeof(WAVEFORMATEX);
    if (!fmt) {
        *size = need;
        return AVIERR_OK;
    }
    if (s->video) {
        BITMAPINFOHEADER b;
        memset(&b, 0, sizeof b);
        b.biSize = sizeof b;
        b.biWidth = f->v.w;
        b.biHeight = f->v.h;
        b.biPlanes = 1;
        b.biBitCount = 24;
        b.biCompression = BI_RGB;
        b.biSizeImage = frame_bytes(&f->v);
        memcpy(fmt, &b, (u32)imin(*size, need));
    } else {
        WAVEFORMATEX w;
        memset(&w, 0, sizeof w);
        w.wFormatTag = WAVE_FORMAT_PCM;
        w.nChannels = (WORD)f->a.channels;
        w.nSamplesPerSec = (DWORD)f->a.rate;
        w.nBlockAlign = (WORD)(f->a.channels * 2);
        w.nAvgBytesPerSec = w.nSamplesPerSec * w.nBlockAlign;
        w.wBitsPerSample = 16;
        memcpy(fmt, &w, (u32)imin(*size, need));
    }
    *size = need;
    return AVIERR_OK;
}

static HRESULT WINAPI s_setformat(IAVIStream *i, LONG p, LPVOID f, LONG n) { return AVIERR_READONLY; }

static HRESULT WINAPI s_read(IAVIStream *i, LONG start, LONG count, LPVOID buf, LONG size, LONG *pbytes, LONG *psamples)
{
    struct stream *s = (struct stream *)i;
    struct mfile *f = s->h->f;
    if (pbytes)
        *pbytes = 0;
    if (psamples)
        *psamples = 0;
    if (s->video) {
        if (start < 0 || start >= (LONG)f->v.nframes)
            return AVIERR_ERROR;
        LONG need = (LONG)frame_bytes(&f->v);
        if (!buf) {
            if (pbytes)
                *pbytes = need;
            if (psamples)
                *psamples = 1;
            return AVIERR_OK;
        }
        if (size < need)
            return AVIERR_BUFFERTOOSMALL;
        EnterCriticalSection(&f->cs);
        int ok = video_frame(f, (u32)start, buf);
        LeaveCriticalSection(&f->cs);
        if (!ok)
            return AVIERR_FILEREAD;
        if (pbytes)
            *pbytes = need;
        if (psamples)
            *psamples = 1;
        return AVIERR_OK;
    }
    LONG total = (LONG)(f->a.frames * 1152), align = f->a.channels * 2;
    if (start < 0 || start >= total)
        return AVIERR_ERROR;
    if (count <= 0 || count == AVISTREAMREAD_CONVENIENT)
        count = 1152 - start % 1152;
    if (count > total - start)
        count = total - start;
    if (!buf) {
        if (pbytes)
            *pbytes = count * align;
        if (psamples)
            *psamples = count;
        return AVIERR_OK;
    }
    if (size < align)
        return AVIERR_BUFFERTOOSMALL;
    if (count > size / align)
        count = size / align;
    EnterCriticalSection(&f->cs);
    LONG done = 0;
    while (done < count) {
        LONG pos = start + done, k = pos / 1152, in = pos % 1152, take = imin(1152 - in, count - done);
        if (!audio_frame(f, (u32)k))
            break;
        memcpy((u8 *)buf + done * align, (u8 *)f->a.pcm + in * align, (u32)(take * align));
        done += take;
    }
    LeaveCriticalSection(&f->cs);
    if (pbytes)
        *pbytes = done * align;
    if (psamples)
        *psamples = done;
    return done ? AVIERR_OK : AVIERR_FILEREAD;
}

static HRESULT WINAPI s_write(IAVIStream *i, LONG st, LONG n, LPVOID b, LONG sz, DWORD fl, LONG *w, LONG *wb) { return AVIERR_READONLY; }
static HRESULT WINAPI s_delete(IAVIStream *i, LONG st, LONG n) { return AVIERR_READONLY; }
static HRESULT WINAPI s_readdata(IAVIStream *i, DWORD fcc, LPVOID buf, LONG *size) { return AVIERR_NODATA; }
static HRESULT WINAPI s_writedata(IAVIStream *i, DWORD fcc, LPVOID b, LONG n) { return AVIERR_READONLY; }
static HRESULT WINAPI s_setinfo(IAVIStream *i, AVISTREAMINFOW *si, LONG n) { return AVIERR_READONLY; }

static IAVIStreamVtbl stream_vt = {
    s_qi, s_addref, s_release, s_create, s_info, s_find, s_readformat, s_setformat, s_read, s_write, s_delete,
    s_readdata, s_writedata, s_setinfo,
};

/* ------------------------------------------------------------ IGetFrame */

static HRESULT WINAPI g_qi(IGetFrame *i, REFIID id, void **out) { return s_qi((IAVIStream *)S_OF_G(i), id, out); }
static ULONG WINAPI g_addref(IGetFrame *i) { return s_addref((IAVIStream *)S_OF_G(i)); }
static ULONG WINAPI g_release(IGetFrame *i) { return s_release((IAVIStream *)S_OF_G(i)); }

static HRESULT WINAPI g_setformat(IGetFrame *i, LPBITMAPINFOHEADER want, LPVOID bits, int x, int y, int dx, int dy)
{
    struct stream *s = S_OF_G(i);
    struct video *v = &s->h->f->v;
    int bpp = 24;
    if (want) {
        if (want->biCompression != BI_RGB || (want->biBitCount != 24 && want->biBitCount != 32) ||
            want->biWidth != v->w || (want->biHeight != v->h && want->biHeight != -v->h && want->biHeight))
            return E_FAIL;
        bpp = want->biBitCount;
    }
    u32 line = ((u32)v->w * (u32)bpp / 8 + 3) & ~3u;
    BITMAPINFOHEADER *o = mem_alloc(sizeof *o + line * (u32)v->h);
    if (!o)
        return E_OUTOFMEMORY;
    if (!s->rgb && !(s->rgb = mem_alloc(frame_bytes(v)))) {
        mem_free(o);
        return E_OUTOFMEMORY;
    }
    o->biSize = sizeof *o;
    o->biWidth = v->w;
    o->biHeight = v->h;
    o->biPlanes = 1;
    o->biBitCount = (WORD)bpp;
    o->biCompression = BI_RGB;
    o->biSizeImage = line * (u32)v->h;
    mem_free(s->out);
    s->out = o;
    s->out_bpp = bpp;
    return S_OK;
}

static LPVOID WINAPI g_getframe(IGetFrame *i, LONG pos)
{
    struct stream *s = S_OF_G(i);
    struct mfile *f = s->h->f;
    if (!s->out && g_setformat(i, NULL, NULL, 0, 0, -1, -1) != S_OK)
        return NULL;
    u8 *bits = (u8 *)(s->out + 1);
    EnterCriticalSection(&f->cs);
    int ok = video_frame(f, (u32)pos, s->out_bpp == 24 ? bits : s->rgb);
    LeaveCriticalSection(&f->cs);
    if (!ok)
        return NULL;
    if (s->out_bpp == 32) {
        u32 sl = ((u32)f->v.w * 3 + 3) & ~3u;
        for (int y = 0; y < f->v.h; y++) {
            const u8 *p = s->rgb + (u32)y * sl;
            u8 *o = bits + (u32)y * (u32)f->v.w * 4;
            for (int x = 0; x < f->v.w; x++, p += 3, o += 4)
                o[0] = p[0], o[1] = p[1], o[2] = p[2], o[3] = 0;
        }
    }
    return s->out;
}

static HRESULT WINAPI g_begin(IGetFrame *i, LONG start, LONG end, LONG rate) { return S_OK; }
static HRESULT WINAPI g_end(IGetFrame *i) { return S_OK; }

static IGetFrameVtbl getframe_vt = { g_qi, g_addref, g_release, g_getframe, g_begin, g_end, g_setformat };

/* ------------------------------------------------------------ IAVIFile */

static HRESULT WINAPI f_qi(IAVIFile *i, REFIID id, void **out)
{
    struct handler *h = (struct handler *)i;
    if (!out)
        return E_POINTER;
    if (same(id, &IID_IUnknown_) || same(id, &IID_IAVIFile_))
        *out = h;
    else if (same(id, &IID_IPersistFile_))
        *out = &h->pvt;
    else
        return *out = NULL, E_NOINTERFACE;
    InterlockedIncrement(&h->ref);
    return S_OK;
}

static ULONG WINAPI f_addref(IAVIFile *i) { return (ULONG)InterlockedIncrement(&((struct handler *)i)->ref); }

static ULONG WINAPI f_release(IAVIFile *i)
{
    struct handler *h = (struct handler *)i;
    LONG r = InterlockedDecrement(&h->ref);
    if (!r) {
        mfile_close(h->f);
        mem_free(h);
        InterlockedDecrement(&objects);
    }
    return (ULONG)r;
}

static HRESULT WINAPI f_info(IAVIFile *i, AVIFILEINFOW *fi, LONG size)
{
    struct handler *h = (struct handler *)i;
    struct mfile *f = h->f;
    if (!fi || !f)
        return AVIERR_BADPARAM;
    AVIFILEINFOW o;
    memset(&o, 0, sizeof o);
    o.dwCaps = AVIFILECAPS_CANREAD | AVIFILECAPS_ALLKEYFRAMES;
    o.dwStreams = (DWORD)(f->has_video + f->has_audio);
    if (f->has_video) {
        o.dwWidth = (DWORD)f->v.w;
        o.dwHeight = (DWORD)f->v.h;
        o.dwRate = f->v.rate;
        o.dwScale = f->v.scale;
        o.dwLength = f->v.nframes;
        o.dwSuggestedBufferSize = frame_bytes(&f->v);
        o.dwMaxBytesPerSec = (DWORD)((u64)frame_bytes(&f->v) * f->v.rate / f->v.scale);
    } else {
        o.dwRate = (DWORD)f->a.rate;
        o.dwScale = 1;
        o.dwLength = f->a.frames * 1152;
        o.dwSuggestedBufferSize = 1152 * 4;
    }
    wname(o.szFileType, "MPEG-1");
    memcpy(fi, &o, (u32)imin(size, (int)sizeof o));
    return AVIERR_OK;
}

static HRESULT WINAPI f_getstream(IAVIFile *i, PAVISTREAM *out, DWORD type, LONG n)
{
    struct handler *h = (struct handler *)i;
    struct mfile *f = h->f;
    if (!out)
        return AVIERR_BADPARAM;
    *out = NULL;
    if (!f)
        return AVIERR_NODATA;
    /* the streams in order: video, then audio */
    int video;
    if (!type) {
        if (n == 0 && f->has_video)
            video = 1;
        else if (n == f->has_video && f->has_audio)
            video = 0;
        else
            return AVIERR_NODATA;
    } else if (type == streamtypeVIDEO && n == 0 && f->has_video) {
        video = 1;
    } else if (type == streamtypeAUDIO && n == 0 && f->has_audio) {
        video = 0;
    } else {
        return AVIERR_NODATA;
    }
    struct stream **slot = video ? &h->vs : &h->as;
    if (*slot) {
        s_addref((IAVIStream *)*slot);
        *out = (PAVISTREAM)*slot;
        return AVIERR_OK;
    }
    struct stream *s = mem_alloc(sizeof *s);
    if (!s)
        return AVIERR_MEMORY;
    s->vt = &stream_vt;
    s->gvt = &getframe_vt;
    s->ref = 1;
    s->h = h;
    s->video = video;
    f_addref(i);
    *slot = s;
    *out = (PAVISTREAM)s;
    return AVIERR_OK;
}

static HRESULT WINAPI f_createstream(IAVIFile *i, PAVISTREAM *out, AVISTREAMINFOW *si) { return AVIERR_READONLY; }
static HRESULT WINAPI f_writedata(IAVIFile *i, DWORD id, LPVOID d, LONG n) { return AVIERR_READONLY; }
static HRESULT WINAPI f_readdata(IAVIFile *i, DWORD id, LPVOID d, LONG *n) { return AVIERR_NODATA; }
static HRESULT WINAPI f_endrecord(IAVIFile *i) { return AVIERR_READONLY; }
static HRESULT WINAPI f_deletestream(IAVIFile *i, DWORD type, LONG n) { return AVIERR_READONLY; }

static IAVIFileVtbl file_vt = {
    f_qi, f_addref, f_release, f_info, f_getstream, f_createstream, f_writedata, f_readdata, f_endrecord,
    f_deletestream,
};

/* ------------------------------------------------------------ IPersistFile */

static HRESULT WINAPI p_qi(IPersistFile *i, REFIID id, void **out) { return f_qi((IAVIFile *)H_OF_P(i), id, out); }
static ULONG WINAPI p_addref(IPersistFile *i) { return f_addref((IAVIFile *)H_OF_P(i)); }
static ULONG WINAPI p_release(IPersistFile *i) { return f_release((IAVIFile *)H_OF_P(i)); }
static HRESULT WINAPI p_classid(IPersistFile *i, CLSID *c)
{
    if (!c)
        return E_POINTER;
    *c = CLSID_MPGFile;
    return S_OK;
}
static HRESULT WINAPI p_isdirty(IPersistFile *i) { return S_FALSE; }

static HRESULT WINAPI p_load(IPersistFile *i, LPCOLESTR name, DWORD mode)
{
    struct handler *h = H_OF_P(i);
    if (!name)
        return E_POINTER;
    if (h->f)
        return E_UNEXPECTED;
    if (mode & (OF_WRITE | OF_READWRITE | OF_CREATE))
        return AVIERR_READONLY;
    char a[MAX_PATH];
    if (!WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL))
        return AVIERR_BADPARAM;
    struct mfile *f = mem_alloc(sizeof *f);
    if (!f)
        return AVIERR_MEMORY;
    InitializeCriticalSection(&f->cs);
    f->h = CreateFileA(a, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f->h == INVALID_HANDLE_VALUE) {
        mfile_close(f);
        return AVIERR_FILEOPEN;
    }
    f->fsize = GetFileSize(f->h, NULL);
    if (!demux_open(f)) {
        mfile_close(f);
        return AVIERR_BADFORMAT;
    }
    f->has_video = f->ves.size && video_index(f);
    f->has_audio = f->aes.size && audio_index(f);
    if (!f->has_video && !f->has_audio) {
        mfile_close(f);
        return AVIERR_BADFORMAT;
    }
    h->f = f;
    u32 k = 0;
    for (; name[k] && k < MAX_PATH - 1; k++)
        h->name[k] = name[k];
    h->name[k] = 0;
    return S_OK;
}

static HRESULT WINAPI p_save(IPersistFile *i, LPCOLESTR n, BOOL r) { return E_NOTIMPL; }
static HRESULT WINAPI p_savecompleted(IPersistFile *i, LPCOLESTR n) { return S_OK; }
static HRESULT WINAPI p_getcurfile(IPersistFile *i, LPOLESTR *n)
{
    if (n)
        *n = NULL;
    return E_NOTIMPL;
}

static IPersistFileVtbl persist_vt = {
    p_qi, p_addref, p_release, p_classid, p_isdirty, p_load, p_save, p_savecompleted, p_getcurfile,
};

/* ------------------------------------------------------------ the class */

static HRESULT WINAPI cf_qi(IClassFactory *s, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    if (same(iid, &IID_IUnknown_) || same(iid, &IID_IClassFactory_)) {
        *out = s;
        InterlockedIncrement(&objects);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI cf_addref(IClassFactory *s) { InterlockedIncrement(&objects); return 2; }
static ULONG WINAPI cf_release(IClassFactory *s) { InterlockedDecrement(&objects); return 1; }
static HRESULT WINAPI cf_create(IClassFactory *s, IUnknown *outer, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    struct handler *h = mem_alloc(sizeof *h);
    if (!h)
        return E_OUTOFMEMORY;
    h->vt = &file_vt;
    h->pvt = &persist_vt;
    h->ref = 1;
    InterlockedIncrement(&objects);
    HRESULT r = f_qi((IAVIFile *)h, iid, out);
    f_release((IAVIFile *)h);
    return r;
}
static HRESULT WINAPI cf_lock(IClassFactory *s, BOOL lock)
{
    if (lock)
        InterlockedIncrement(&objects);
    else
        InterlockedDecrement(&objects);
    return S_OK;
}
static const IClassFactoryVtbl cf_vt = { cf_qi, cf_addref, cf_release, cf_create, cf_lock };
static IClassFactory factory = { (IClassFactoryVtbl *)&cf_vt };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID cls, REFIID iid, LPVOID *out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!same(cls, &CLSID_MPGFile))
        return CLASS_E_CLASSNOTAVAILABLE;
    return cf_qi(&factory, iid, out);
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return objects ? S_FALSE : S_OK; }

/* ------------------------------------------------------------ registration */

static const char *const exts[] = { "MPG", "MPEG", "MPE", "M1V", "MPA", "MP2" };

static void set_str(HKEY root, const char *key, const char *name, const char *v)
{
    HKEY k;
    if (RegCreateKeyA(root, key, &k))
        return;
    RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)v, strlen(v) + 1);
    RegCloseKey(k);
}

EXPORT HRESULT WINAPI DllRegisterServer(void)
{
    char id[40], key[96], dll[MAX_PATH];
    const GUID *g = &CLSID_MPGFile;
    snprintf_(id, sizeof id, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", (unsigned long)g->Data1, g->Data2,
              g->Data3, g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6],
              g->Data4[7]);
    if (!GetModuleFileNameA(module, dll, sizeof dll))
        strncpy_(dll, "MPGFILE.DLL", sizeof dll);
    snprintf_(key, sizeof key, "CLSID\\%s", id);
    set_str(HKEY_CLASSES_ROOT, key, NULL, "MPEG-1 file reader");
    snprintf_(key, sizeof key, "CLSID\\%s\\InprocServer32", id);
    set_str(HKEY_CLASSES_ROOT, key, NULL, dll);
    set_str(HKEY_CLASSES_ROOT, key, "ThreadingModel", "Both");
    for (u32 i = 0; i < sizeof exts / sizeof exts[0]; i++) {
        snprintf_(key, sizeof key, "AVIFile\\Extensions\\%s", exts[i]);
        set_str(HKEY_CLASSES_ROOT, key, NULL, id);
    }
    return S_OK;
}

EXPORT HRESULT WINAPI DllUnregisterServer(void)
{
    char key[96];
    for (u32 i = 0; i < sizeof exts / sizeof exts[0]; i++) {
        snprintf_(key, sizeof key, "AVIFile\\Extensions\\%s", exts[i]);
        RegDeleteKeyA(HKEY_CLASSES_ROOT, key);
    }
    RegDeleteKeyA(HKEY_CLASSES_ROOT, "CLSID\\{D23571A7-C75B-409A-BDFE-AF85A5C0EE9A}\\InprocServer32");
    RegDeleteKeyA(HKEY_CLASSES_ROOT, "CLSID\\{D23571A7-C75B-409A-BDFE-AF85A5C0EE9A}");
    return S_OK;
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH)
        module = h;
    return TRUE;
}
