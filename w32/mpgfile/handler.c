/* MPGFILE.DLL's COM side: the AVIFile file handler for MPEG-1 (IAVIFile
 * with IPersistFile, IAVIStream for the video and the sound, IGetFrame on
 * the video stream) and its registration: the class
 * under HKCR\CLSID and the extensions under HKCR\AVIFile\Extensions,
 * where AVIFIL32 looks for the handler of a file that is not RIFF AVI.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mpg.h"
#include "../lib/com.h"
#include "../lib/guidstr.h"
#include "../lib/openmedia.h"
#include <stddef.h>

static const GUID CLSID_MPGFile = CLSID_MPGFILE_INIT;
static const GUID IID_IPersistFile_ = { 0x0000010b, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IAVIFile_ = { 0x00020020, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IAVIStream_ = { 0x00020021, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IGetFrame_ = { 0x00020023, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };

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
    enum yuv_out pixels;                /* what Read gives */
    /* IGetFrame */
    BITMAPINFOHEADER *out;              /* the packed DIB GetFrame gives */
    enum yuv_out out_pixels;
};

#define H_OF_P(p) OBJ(struct handler, pvt, p)
#define S_OF_G(p) OBJ(struct stream, gvt, p)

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

static u32 frame_bytes(const struct video *v, enum yuv_out p) { return video_line(v, p) * (u32)v->h; }

/* The formats of the frames: 24 bits unless the program asks for another
 * (IAVIStream::SetFormat for Read, IGetFrame::SetFormat for GetFrame), so
 * that a player has them in the pixels of its screen. */
static const DWORD masks_565[3] = { 0xF800, 0x7E0, 0x1F };

/* the header, with the masks of 5-6-5, at out (room for 52 bytes); its size */
static u32 describe(const struct video *v, enum yuv_out p, BITMAPINFOHEADER *out)
{
    memset(out, 0, sizeof *out);
    out->biSize = sizeof *out;
    out->biWidth = v->w;
    out->biHeight = v->h;
    out->biPlanes = 1;
    out->biBitCount = (WORD)yuv_bits(p);
    out->biCompression = p == YUV_565 ? BI_BITFIELDS : BI_RGB;
    out->biSizeImage = frame_bytes(v, p);
    if (p != YUV_565)
        return sizeof *out;
    memcpy(out + 1, masks_565, sizeof masks_565);
    return sizeof *out + sizeof masks_565;
}

/* the pixels a header asks for; 0 if we do not make them */
static int pixels_of(const struct video *v, const BITMAPINFOHEADER *want, enum yuv_out *p)
{
    if ((want->biWidth && want->biWidth != v->w) || (want->biHeight && want->biHeight != v->h && want->biHeight != -v->h))
        return 0;
    if (want->biCompression == BI_BITFIELDS && want->biBitCount == 16 && !memcmp((const u8 *)want + want->biSize, masks_565, sizeof masks_565))
        *p = YUV_565;
    else if (want->biCompression == BI_RGB && (want->biBitCount == 16 || want->biBitCount == 24 || want->biBitCount == 32))
        *p = want->biBitCount == 16 ? YUV_555 : want->biBitCount == 24 ? YUV_24 : YUV_32;
    else
        return 0;
    return 1;
}

/* ------------------------------------------------------------ IAVIStream */

static ULONG WINAPI f_release(IAVIFile *i);
static void s_end(struct stream *s)
{
    if (s->video)
        s->h->vs = NULL;
    else
        s->h->as = NULL;
    mem_free(s->out);
    f_release((IAVIFile *)s->h);
}
COM_COUNT(s, IAVIStream, struct stream)

static HRESULT WINAPI s_qi(IAVIStream *i, REFIID id, void **out)
{
    static const struct com_if ifs[] = {
        { &IID_IGetFrame_, offsetof(struct stream, gvt) },      /* the video's only */
        { &IID_IAVIStream_, 0 }, { NULL, 0 },
    };
    struct stream *s = (struct stream *)i;
    return com_query(s, &s->ref, ifs + !s->video, id, out);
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
        o.dwSuggestedBufferSize = frame_bytes(&f->v, s->pixels);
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
        o.dwLength = f->a.length;
        o.dwSuggestedBufferSize = (DWORD)f->a.samples * align;
        o.dwQuality = (DWORD)-1;
        wname(o.szName, "MPEG audio");
    }
    memcpy(si, &o, (u32)imin(size, (int)sizeof o));
    return AVIERR_OK;
}

static LONG WINAPI s_find(IAVIStream *i, LONG pos, LONG flags)
{
    struct stream *s = (struct stream *)i;
    struct mfile *f = s->h->f;
    LONG len = s->video ? (LONG)f->v.nframes : (LONG)f->a.length;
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
    DWORD video[(sizeof(BITMAPINFOHEADER) + sizeof masks_565) / 4];
    LONG need = s->video ? (LONG)describe(&f->v, s->pixels, (BITMAPINFOHEADER *)video) : (LONG)sizeof(WAVEFORMATEX);
    if (!fmt) {
        *size = need;
        return AVIERR_OK;
    }
    if (s->video) {
        memcpy(fmt, video, (u32)imin(*size, need));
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

/* The file is only read, but the pixels of the frames are the reader's
 * choice: MCIAVI32 asks for those of the screen. */
static HRESULT WINAPI s_setformat(IAVIStream *i, LONG p, LPVOID fmt, LONG n)
{
    struct stream *s = (struct stream *)i;
    const BITMAPINFOHEADER *want = fmt;
    if (!s->video)
        return AVIERR_READONLY;
    if (!want || n < (LONG)sizeof *want || (want->biCompression == BI_BITFIELDS && n < (LONG)(want->biSize + sizeof masks_565)))
        return AVIERR_BADPARAM;
    return pixels_of(&s->h->f->v, want, &s->pixels) ? AVIERR_OK : AVIERR_UNSUPPORTED;
}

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
        LONG need = (LONG)frame_bytes(&f->v, s->pixels);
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
        int ok = video_frame(f, (u32)start, buf, s->pixels);
        LeaveCriticalSection(&f->cs);
        if (!ok)
            return AVIERR_FILEREAD;
        if (pbytes)
            *pbytes = need;
        if (psamples)
            *psamples = 1;
        return AVIERR_OK;
    }
    /* the sound goes on past the stream's length if there is more of it
     * (audio_index) */
    LONG in_frame = f->a.samples, align = f->a.channels * 2;
    EnterCriticalSection(&f->cs);
    int there = start >= 0 && audio_has(f, (u32)(start / in_frame));
    LeaveCriticalSection(&f->cs);
    if (!there)
        return AVIERR_ERROR;
    if (count <= 0 || count == AVISTREAMREAD_CONVENIENT)
        count = in_frame - start % in_frame;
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
        LONG pos = start + done, k = pos / in_frame, in = pos % in_frame, take = imin(in_frame - in, count - done);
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

COM_FACE(g, IGetFrame, s, struct stream, gvt)

static HRESULT WINAPI g_setformat(IGetFrame *i, LPBITMAPINFOHEADER want, LPVOID bits, int x, int y, int dx, int dy)
{
    struct stream *s = S_OF_G(i);
    struct video *v = &s->h->f->v;
    enum yuv_out p = YUV_24;
    if (want && want != (LPBITMAPINFOHEADER)AVIGETFRAMEF_BESTDISPLAYFMT && !pixels_of(v, want, &p))
        return E_FAIL;
    BITMAPINFOHEADER *o = mem_alloc_raw(sizeof *o + sizeof masks_565 + frame_bytes(v, p));
    if (!o)
        return E_OUTOFMEMORY;
    describe(v, p, o);
    mem_free(s->out);
    s->out = o;
    s->out_pixels = p;
    return S_OK;
}

static LPVOID WINAPI g_getframe(IGetFrame *i, LONG pos)
{
    struct stream *s = S_OF_G(i);
    struct mfile *f = s->h->f;
    if (!s->out && g_setformat(i, NULL, NULL, 0, 0, -1, -1) != S_OK)
        return NULL;
    u8 *bits = (u8 *)(s->out + 1) + (s->out_pixels == YUV_565 ? sizeof masks_565 : 0);
    EnterCriticalSection(&f->cs);
    int ok = video_frame(f, (u32)pos, bits, s->out_pixels);
    LeaveCriticalSection(&f->cs);
    return ok ? s->out : NULL;
}

static HRESULT WINAPI g_begin(IGetFrame *i, LONG start, LONG end, LONG rate) { return S_OK; }
static HRESULT WINAPI g_end(IGetFrame *i) { return S_OK; }

static IGetFrameVtbl getframe_vt = { g_qi, g_addref, g_release, g_getframe, g_begin, g_end, g_setformat };

/* ------------------------------------------------------------ IAVIFile */

static const struct com_if f_ifs[] = {
    { &IID_IAVIFile_, 0 }, { &IID_IPersistFile_, offsetof(struct handler, pvt) }, { NULL, 0 },
};
static void f_end(struct handler *h) { mfile_close(h->f); }
COM_OBJECT(f, IAVIFile, struct handler)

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
        o.dwSuggestedBufferSize = frame_bytes(&f->v, YUV_24);
        o.dwMaxBytesPerSec = (DWORD)((u64)frame_bytes(&f->v, YUV_24) * f->v.rate / f->v.scale);
    } else {
        o.dwRate = (DWORD)f->a.rate;
        o.dwScale = 1;
        o.dwLength = f->a.length;
        o.dwSuggestedBufferSize = (DWORD)(f->a.samples * f->a.channels) * 2;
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
        *out = com_ref(*slot);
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
    s->pixels = YUV_24;
    f_addref(i);
    com_add();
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

COM_FACE(p, IPersistFile, f, struct handler, pvt)
COM_GET(p_classid, IPersistFile, CLSID, CLSID_MPGFile)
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

static HRESULT create(REFIID iid, void **out)
{
    struct handler *h = mem_alloc(sizeof *h);
    if (!h)
        return E_OUTOFMEMORY;
    h->vt = &file_vt;
    h->pvt = &persist_vt;
    h->ref = 1;
    com_add();
    HRESULT r = f_qi((IAVIFile *)h, iid, out);
    f_release((IAVIFile *)h);
    return r;
}
const struct com_class com_classes[] = { COM_CLASS(&CLSID_MPGFile, create, .name = "MPEG-1 file reader") };
const unsigned com_nclasses = 1;

/* ------------------------------------------------------------ registration */

static const char *const exts[] = { "MPG", "MPEG", "MPE", "M1V", "MPA", "MP2", "MP3" };

EXPORT HRESULT WINAPI DllRegisterServer(void)
{
    char id[GUID_TEXT], key[96];
    guid_str(&CLSID_MPGFile, id);
    com_register();
    for (u32 i = 0; i < sizeof exts / sizeof exts[0]; i++) {
        snprintf_(key, sizeof key, "AVIFile\\Extensions\\%s", exts[i]);
        RegSetValueA(HKEY_CLASSES_ROOT, key, REG_SZ, id, GUID_TEXT - 1);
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
    return com_unregister();
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
