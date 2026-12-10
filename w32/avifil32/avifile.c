/* AVI files for reading: the RIFF 'AVI ' form as the Video for Windows
 * SDK and Microsoft's "AVI RIFF File Reference" describe it, and the
 * IAVIFile / IAVIStream objects over it.
 *
 *   RIFF 'AVI '  LIST 'hdrl' (avih, LIST 'strl' (strh strf [strd] [strn]) ...)
 *                LIST 'movi' (chunks "NNtt", or LIST 'rec ' groups of them)
 *                idx1 (ckid, flags, offset, size of every chunk)
 *
 * Chunk "NNtt": NN is the stream number in hex, tt the kind (dc, db: a
 * frame; wb: audio; pc: a palette change). Offsets in idx1 count from the
 * 'movi' list type, or in some files from the start of the file: the
 * first entry tells which. Without idx1 the movi list is walked; then
 * only the first video frame counts as a key frame.
 * Our choices: files open for reading only (writing, saving and editing
 * report AVIERR_UNSUPPORTED or AVIERR_READONLY); OpenDML (AVI 2.0)
 * extensions are not read, an "AVIX" continuation is ignored. Files of
 * other kinds go to the file handler registered for their extension
 * (MPGFILE.DLL for MPEG-1).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "avi.h"

DEFINE_GUID(IID_IUnknown_, 0x00000000, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
DEFINE_GUID(IID_IClassFactory_, 0x00000001, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
DEFINE_GUID(IID_IPersistFile_, 0x0000010b, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);

static LONG dll_refs;
static int same(REFIID a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

int avi_read(struct afile *f, u32 off, void *buf, u32 n)
{
    DWORD got = 0;
    EnterCriticalSection(&f->cs);
    int ok = SetFilePointer(f->h, (LONG)off, NULL, FILE_BEGIN) == off && ReadFile(f->h, buf, n, &got, NULL) && got == n;
    LeaveCriticalSection(&f->cs);
    return ok;
}

/* --- IAVIStream ----------------------------------------------------- */

static HRESULT WINAPI s_qi(IAVIStream *i, REFIID id, void **out)
{
    if (!out)
        return E_POINTER;
    if (same(id, &IID_IUnknown_) || same(id, &IID_IAVIStream)) {
        *out = i;
        IAVIStream_AddRef(i);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI s_addref(IAVIStream *i)
{
    struct astream *s = (struct astream *)i;
    if (InterlockedIncrement(&s->ref) == 1)
        IAVIFile_AddRef((IAVIFile *)s->f);
    return (ULONG)s->ref;
}

static ULONG WINAPI s_release(IAVIStream *i)
{
    struct astream *s = (struct astream *)i;
    LONG r = InterlockedDecrement(&s->ref);
    if (r == 0)
        IAVIFile_Release((IAVIFile *)s->f);
    return (ULONG)(r < 0 ? 0 : r);
}

static HRESULT WINAPI s_create(IAVIStream *i, LPARAM a, LPARAM b) { return AVIERR_UNSUPPORTED; }

static HRESULT WINAPI s_info(IAVIStream *i, AVISTREAMINFOW *si, LONG size)
{
    struct astream *s = (struct astream *)i;
    if (!si)
        return AVIERR_BADPARAM;
    if (size < 0)
        return AVIERR_BADSIZE;
    memcpy(si, &s->info, (unsigned)(size < (LONG)sizeof s->info ? size : (LONG)sizeof s->info));
    return size < (LONG)sizeof s->info ? AVIERR_BUFFERTOOSMALL : AVIERR_OK;
}

int avi_chunk_of(const struct astream *s, LONG pos)
{
    LONG rel = pos - (LONG)s->info.dwStart;
    if (rel < 0 || (u32)rel >= s->samples)
        return -1;
    if (!s->first)
        return rel;
    u32 lo = 0, hi = s->n;                      /* the last chunk with first <= rel */
    while (hi - lo > 1) {
        u32 m = (lo + hi) / 2;
        if (s->first[m] <= (u32)rel)
            lo = m;
        else
            hi = m;
    }
    return (int)lo;
}

static u32 chunk_samples(const struct astream *s, u32 c)
{
    return s->first ? (c + 1 < s->n ? s->first[c + 1] : s->samples) - s->first[c] : 1;
}

LONG avi_find(struct astream *s, LONG pos, LONG flags)
{
    LONG start = (LONG)s->info.dwStart, end = start + (LONG)s->samples;
    if (flags & FIND_FROM_START) {
        pos = start;
        flags = (flags & ~FIND_DIR) | FIND_NEXT;
    }
    if (pos < start)
        pos = flags & FIND_NEXT ? start : -1;
    if (pos < 0)
        return -1;
    if ((flags & FIND_TYPE) == FIND_FORMAT) {   /* the format never changes */
        if (flags & FIND_NEXT)
            return pos <= start ? start : -1;
        return start;
    }
    if (pos >= end) {
        if (flags & FIND_NEXT)
            return -1;
        pos = end - 1;
    }
    int c = avi_chunk_of(s, pos);
    if (c < 0)
        return -1;
    int step = flags & FIND_NEXT ? 1 : -1;
    for (; c >= 0 && (u32)c < s->n; c += step) {
        const struct chunk *k = &s->ck[c];
        int ok = (flags & FIND_TYPE) == FIND_ANY ? k->size != 0 :
                 (flags & FIND_TYPE) == FIND_KEY ? (k->flags & AVIIF_KEYFRAME) != 0 || s->first : 1;
        if (!ok)
            continue;
        LONG at = start + (LONG)(s->first ? s->first[c] : (u32)c);
        if (s->first && at < pos && step > 0)
            at = pos;                           /* inside a chunk of audio samples */
        if (s->first && step < 0 && pos >= at && pos < at + (LONG)chunk_samples(s, (u32)c))
            at = pos;
        switch (flags & FIND_RET) {
        case FIND_LENGTH: case FIND_SIZE: return (LONG)k->size;
        case FIND_OFFSET: return (LONG)k->off;
        case FIND_INDEX: return c;
        default: return at;
        }
    }
    return -1;
}

static LONG WINAPI s_find(IAVIStream *i, LONG pos, LONG flags) { return avi_find((struct astream *)i, pos, flags); }

static HRESULT WINAPI s_readformat(IAVIStream *i, LONG pos, LPVOID fmt, LONG *size)
{
    struct astream *s = (struct astream *)i;
    if (!size)
        return AVIERR_BADPARAM;
    if (!fmt) {
        *size = s->fmtsize;
        return AVIERR_OK;
    }
    LONG n = *size < s->fmtsize ? *size : s->fmtsize;
    memcpy(fmt, s->fmt, (unsigned)n);
    /* palette changes up to pos */
    if (s->npc && s->info.fccType == streamtypeVIDEO && s->fmtsize >= (LONG)sizeof(BITMAPINFOHEADER)) {
        BITMAPINFOHEADER *bi = fmt;
        RGBQUAD *pal = (RGBQUAD *)((u8 *)fmt + bi->biSize);
        LONG cols = (n - (LONG)bi->biSize) / 4;
        for (u32 k = 0; k < s->npc && (LONG)s->pc[k].at <= pos - (LONG)s->info.dwStart; k++) {
            u8 b[4 + 256 * 4];
            u32 sz = s->pc[k].size < sizeof b ? s->pc[k].size : sizeof b;
            if (sz < 4 || !avi_read(s->f, s->pc[k].off, b, sz))
                continue;
            u32 first = b[0], cnt = b[1] ? b[1] : 256;
            for (u32 e = 0; e < cnt && 4 + e * 4 + 4 <= sz && (LONG)(first + e) < cols; e++) {
                pal[first + e].rgbRed = b[4 + e * 4];
                pal[first + e].rgbGreen = b[5 + e * 4];
                pal[first + e].rgbBlue = b[6 + e * 4];
                pal[first + e].rgbReserved = 0;
            }
        }
    }
    HRESULT r = *size < s->fmtsize ? AVIERR_BUFFERTOOSMALL : AVIERR_OK;
    *size = n;
    return r;
}

static HRESULT WINAPI s_setformat(IAVIStream *i, LONG pos, LPVOID fmt, LONG size) { return AVIERR_READONLY; }

static HRESULT WINAPI s_read(IAVIStream *i, LONG start, LONG count, LPVOID buf, LONG size, LONG *pbytes, LONG *psamples)
{
    struct astream *s = (struct astream *)i;
    LONG dummy1, dummy2;
    if (!pbytes) pbytes = &dummy1;
    if (!psamples) psamples = &dummy2;
    *pbytes = *psamples = 0;
    int c = avi_chunk_of(s, start);
    if (c < 0)
        return AVIERR_OK;                       /* nothing there */
    if (!s->first) {                            /* a chunk is a sample */
        const struct chunk *k = &s->ck[c];
        *pbytes = (LONG)k->size;
        *psamples = 1;
        if (!buf)
            return AVIERR_OK;
        if (size < (LONG)k->size)
            return AVIERR_BUFFERTOOSMALL;
        if (k->size && !avi_read(s->f, k->off, buf, k->size)) {
            *pbytes = *psamples = 0;
            return AVIERR_FILEREAD;
        }
        return AVIERR_OK;
    }
    u32 ss = s->info.dwSampleSize, rel = (u32)(start - (LONG)s->info.dwStart);
    u32 left = s->samples - rel;
    u32 want = count < 0 ? chunk_samples(s, (u32)c) - (rel - s->first[c]) : (u32)count;
    if (want > left)
        want = left;
    if (!buf) {
        *pbytes = (LONG)(want * ss);
        *psamples = (LONG)want;
        return AVIERR_OK;
    }
    if (want > (u32)size / ss)
        want = (u32)size / ss;
    if (!want && count)
        return AVIERR_BUFFERTOOSMALL;
    u8 *o = buf;
    u32 done = 0;
    while (done < want && (u32)c < s->n) {
        u32 in = rel + done - s->first[c], k = chunk_samples(s, (u32)c) - in;
        if (k > want - done)
            k = want - done;
        if (!avi_read(s->f, s->ck[c].off + in * ss, o, k * ss))
            break;
        o += k * ss;
        done += k;
        c++;
    }
    *pbytes = (LONG)(done * ss);
    *psamples = (LONG)done;
    return done || !want ? AVIERR_OK : AVIERR_FILEREAD;
}

static HRESULT WINAPI s_write(IAVIStream *i, LONG st, LONG n, LPVOID b, LONG sz, DWORD f, LONG *w, LONG *wb) { return AVIERR_READONLY; }
static HRESULT WINAPI s_delete(IAVIStream *i, LONG st, LONG n) { return AVIERR_READONLY; }

static HRESULT WINAPI s_readdata(IAVIStream *i, DWORD fcc, LPVOID buf, LONG *size)
{
    struct astream *s = (struct astream *)i;
    if (!size)
        return AVIERR_BADPARAM;
    if (fcc != FCC('s', 't', 'r', 'd') || !s->strd) {
        *size = 0;
        return AVIERR_NODATA;
    }
    if (!buf) {
        *size = s->strdsize;
        return AVIERR_OK;
    }
    LONG n = *size < s->strdsize ? *size : s->strdsize;
    memcpy(buf, s->strd, (unsigned)n);
    HRESULT r = *size < s->strdsize ? AVIERR_BUFFERTOOSMALL : AVIERR_OK;
    *size = n;
    return r;
}

static HRESULT WINAPI s_writedata(IAVIStream *i, DWORD fcc, LPVOID b, LONG n) { return AVIERR_READONLY; }
static HRESULT WINAPI s_setinfo(IAVIStream *i, AVISTREAMINFOW *si, LONG n) { return AVIERR_READONLY; }

static IAVIStreamVtbl stream_vt = {
    s_qi, s_addref, s_release, s_create, s_info, s_find, s_readformat, s_setformat,
    s_read, s_write, s_delete, s_readdata, s_writedata, s_setinfo,
};

/* --- IAVIFile --------------------------------------------------------- */

static HRESULT WINAPI f_qi(IAVIFile *i, REFIID id, void **out)
{
    if (!out)
        return E_POINTER;
    if (same(id, &IID_IUnknown_) || same(id, &IID_IAVIFile)) {
        *out = i;
        IAVIFile_AddRef(i);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI f_addref(IAVIFile *i) { return (ULONG)InterlockedIncrement(&((struct afile *)i)->ref); }

static void file_free(struct afile *f)
{
    for (int k = 0; k < f->ns; k++) {
        struct astream *s = f->s[k];
        mem_free(s->fmt);
        mem_free(s->strd);
        mem_free(s->ck);
        mem_free(s->first);
        mem_free(s->pc);
        mem_free(s);
    }
    if (f->h != INVALID_HANDLE_VALUE)
        CloseHandle(f->h);
    DeleteCriticalSection(&f->cs);
    mem_free(f);
    InterlockedDecrement(&dll_refs);
}

static ULONG WINAPI f_release(IAVIFile *i)
{
    struct afile *f = (struct afile *)i;
    LONG r = InterlockedDecrement(&f->ref);
    if (r == 0)
        file_free(f);
    return (ULONG)(r < 0 ? 0 : r);
}

static HRESULT WINAPI f_info(IAVIFile *i, AVIFILEINFOW *fi, LONG size)
{
    struct afile *f = (struct afile *)i;
    if (!fi)
        return AVIERR_BADPARAM;
    if (size < 0)
        return AVIERR_BADSIZE;
    memcpy(fi, &f->info, (unsigned)(size < (LONG)sizeof f->info ? size : (LONG)sizeof f->info));
    return size < (LONG)sizeof f->info ? AVIERR_BUFFERTOOSMALL : AVIERR_OK;
}

static HRESULT WINAPI f_getstream(IAVIFile *i, PAVISTREAM *out, DWORD type, LONG n)
{
    struct afile *f = (struct afile *)i;
    if (!out)
        return AVIERR_BADPARAM;
    *out = NULL;
    for (int k = 0; k < f->ns; k++)
        if (!type || f->s[k]->info.fccType == type) {
            if (n-- == 0) {
                *out = (PAVISTREAM)f->s[k];
                IAVIStream_AddRef(*out);
                return AVIERR_OK;
            }
        }
    return AVIERR_NODATA;
}

static HRESULT WINAPI f_createstream(IAVIFile *i, PAVISTREAM *out, AVISTREAMINFOW *si)
{
    if (out)
        *out = NULL;
    return AVIERR_READONLY;
}
static HRESULT WINAPI f_writedata(IAVIFile *i, DWORD id, LPVOID d, LONG n) { return AVIERR_READONLY; }
static HRESULT WINAPI f_readdata(IAVIFile *i, DWORD id, LPVOID d, LONG *n)
{
    if (n)
        *n = 0;
    return AVIERR_NODATA;
}
static HRESULT WINAPI f_endrecord(IAVIFile *i) { return AVIERR_READONLY; }
static HRESULT WINAPI f_deletestream(IAVIFile *i, DWORD type, LONG n) { return AVIERR_READONLY; }

static IAVIFileVtbl file_vt = {
    f_qi, f_addref, f_release, f_info, f_getstream, f_createstream, f_writedata, f_readdata,
    f_endrecord, f_deletestream,
};

/* --- parsing -------------------------------------------------------- */

static void *dup(const u8 *p, u32 n)
{
    void *d = mem_alloc(n ? n : 1);
    if (d)
        memcpy(d, p, n);
    return d;
}

static void parse_strl(struct afile *f, const u8 *p, u32 n)
{
    if (f->ns >= MAX_STREAMS)
        return;
    struct astream *s = mem_alloc(sizeof *s);
    if (!s)
        return;
    s->vt = &stream_vt;
    s->f = f;
    s->no = f->ns;
    int have_strh = 0;
    for (u32 o = 0; o + 8 <= n;) {
        u32 id = le32(p + o), sz = le32(p + o + 4);
        const u8 *d = p + o + 8;
        if (sz > n - o - 8)
            sz = n - o - 8;
        if (id == FCC('s', 't', 'r', 'h') && sz >= 48) {
            AVISTREAMINFOW *si = &s->info;
            si->fccType = le32(d);
            si->fccHandler = le32(d + 4);
            si->dwFlags = le32(d + 8);
            si->wPriority = (WORD)(d[12] | d[13] << 8);
            si->wLanguage = (WORD)(d[14] | d[15] << 8);
            si->dwInitialFrames = le32(d + 16);
            si->dwScale = le32(d + 20);
            si->dwRate = le32(d + 24);
            si->dwStart = le32(d + 28);
            si->dwLength = le32(d + 32);
            si->dwSuggestedBufferSize = le32(d + 36);
            si->dwQuality = le32(d + 40);
            si->dwSampleSize = le32(d + 44);
            if (sz >= 56) {
                si->rcFrame.left = (s16)(d[48] | d[49] << 8);
                si->rcFrame.top = (s16)(d[50] | d[51] << 8);
                si->rcFrame.right = (s16)(d[52] | d[53] << 8);
                si->rcFrame.bottom = (s16)(d[54] | d[55] << 8);
            }
            si->dwCaps = AVIFILECAPS_CANREAD;
            if (!si->dwScale)
                si->dwScale = 1;
            have_strh = 1;
        } else if (id == FCC('s', 't', 'r', 'f') && !s->fmt) {
            s->fmt = dup(d, sz);
            s->fmtsize = (LONG)sz;
        } else if (id == FCC('s', 't', 'r', 'd') && !s->strd) {
            s->strd = dup(d, sz);
            s->strdsize = (LONG)sz;
        } else if (id == FCC('s', 't', 'r', 'n')) {
            for (u32 k = 0; k < sz && k < 63 && d[k]; k++)
                s->info.szName[k] = (WCHAR)d[k];
        }
        o += 8 + sz + (sz & 1);
    }
    if (!have_strh || !s->fmt) {
        mem_free(s->fmt);
        mem_free(s->strd);
        mem_free(s);
        return;
    }
    /* a video frame's rectangle defaults to the whole picture */
    if (s->info.fccType == streamtypeVIDEO && s->fmtsize >= 12 && s->info.rcFrame.right <= s->info.rcFrame.left) {
        const BITMAPINFOHEADER *bi = (const void *)s->fmt;
        s->info.rcFrame.right = bi->biWidth;
        s->info.rcFrame.bottom = bi->biHeight < 0 ? -bi->biHeight : bi->biHeight;
    }
    f->s[f->ns++] = s;
}

static void parse_hdrl(struct afile *f, const u8 *p, u32 n)
{
    for (u32 o = 0; o + 8 <= n;) {
        u32 id = le32(p + o), sz = le32(p + o + 4);
        const u8 *d = p + o + 8;
        if (sz > n - o - 8)
            sz = n - o - 8;
        if (id == FCC('a', 'v', 'i', 'h') && sz >= 40) {
            f->info.dwScale = le32(d);          /* microseconds per frame */
            f->info.dwRate = 1000000;
            f->info.dwMaxBytesPerSec = le32(d + 4);
            f->info.dwFlags = le32(d + 12) & (AVIFILEINFO_HASINDEX | AVIFILEINFO_MUSTUSEINDEX |
                                              AVIFILEINFO_ISINTERLEAVED | AVIFILEINFO_TRUSTCKTYPE |
                                              AVIFILEINFO_WASCAPTUREFILE | AVIFILEINFO_COPYRIGHTED);
            f->info.dwLength = le32(d + 16);
            f->info.dwSuggestedBufferSize = le32(d + 28);
            f->info.dwWidth = le32(d + 32);
            f->info.dwHeight = le32(d + 36);
        } else if (id == FCC('L', 'I', 'S', 'T') && sz >= 4 && le32(d) == FCC('s', 't', 'r', 'l'))
            parse_strl(f, d + 4, sz - 4);
        o += 8 + sz + (sz & 1);
    }
}

static int hexdig(u8 c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static void add_chunk(struct afile *f, u32 ckid, u32 off, u32 size, u32 flags)
{
    int a = hexdig((u8)ckid), b = hexdig((u8)(ckid >> 8));
    if (a < 0 || b < 0 || a * 16 + b >= f->ns)
        return;
    struct astream *s = f->s[a * 16 + b];
    if ((ckid >> 16) == ('p' | 'c' << 8)) {
        if (s->npc == s->cappc) {
            u32 nc = s->cappc ? s->cappc * 2 : 8;
            struct palchange *q = mem_alloc(nc * sizeof *q);
            if (!q)
                return;
            memcpy(q, s->pc, s->npc * sizeof *q);
            mem_free(s->pc);
            s->pc = q;
            s->cappc = nc;
        }
        s->pc[s->npc].at = s->n;
        s->pc[s->npc].off = off;
        s->pc[s->npc++].size = size;
        return;
    }
    if (s->n == s->cap) {
        u32 nc = s->cap ? s->cap * 2 : 64;
        struct chunk *q = mem_alloc_raw(nc * sizeof *q);
        if (!q)
            return;
        memcpy(q, s->ck, s->n * sizeof *q);
        mem_free(s->ck);
        s->ck = q;
        s->cap = nc;
    }
    s->ck[s->n].off = off;
    s->ck[s->n].size = size;
    s->ck[s->n++].flags = flags;
}

static void read_idx1(struct afile *f, const u8 *p, u32 n, u32 movi)
{
    u32 base = movi;
    for (u32 o = 0; o + 16 <= n; o += 16) {      /* which base do offsets count from? */
        u32 id = le32(p + o), fl = le32(p + o + 4), off = le32(p + o + 8);
        if (fl & AVIIF_LIST || id == FCC('r', 'e', 'c', ' '))
            continue;
        u8 b[4];
        if (avi_read(f, movi + off, b, 4) && le32(b) == id)
            base = movi;
        else if (avi_read(f, off, b, 4) && le32(b) == id)
            base = 0;
        break;
    }
    for (u32 o = 0; o + 16 <= n; o += 16) {
        u32 id = le32(p + o), fl = le32(p + o + 4);
        if (fl & AVIIF_LIST || id == FCC('r', 'e', 'c', ' '))
            continue;
        add_chunk(f, id, base + le32(p + o + 8) + 8, le32(p + o + 12), fl);
    }
}

static void walk_movi(struct afile *f, u32 p, u32 end)
{
    while (p + 8 <= end) {
        u8 h[12];
        if (!avi_read(f, p, h, 12) && !avi_read(f, p, h, 8))
            return;
        u32 id = le32(h), sz = le32(h + 4);
        if (id == FCC('L', 'I', 'S', 'T')) {
            p += 12;                            /* 'rec ': its chunks follow */
            continue;
        }
        if (id != FCC('J', 'U', 'N', 'K'))
            add_chunk(f, id, p + 8, sz, 0);
        p += 8 + sz + (sz & 1);
    }
    for (int k = 0; k < f->ns; k++) {
        struct astream *s = f->s[k];
        int all = s->info.fccType != streamtypeVIDEO ||
                  (s->fmtsize >= 20 && ((const BITMAPINFOHEADER *)s->fmt)->biCompression == BI_RGB);
        for (u32 c = 0; c < s->n; c++)
            if (all || c == 0)
                s->ck[c].flags |= AVIIF_KEYFRAME;
    }
}

static HRESULT open_file(const char *name, struct afile **out)
{
    *out = NULL;
    HANDLE h = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return AVIERR_FILEOPEN;
    struct afile *f = mem_alloc(sizeof *f);
    if (!f) {
        CloseHandle(h);
        return AVIERR_MEMORY;
    }
    InterlockedIncrement(&dll_refs);
    f->vt = &file_vt;
    f->ref = 1;
    f->h = h;
    InitializeCriticalSection(&f->cs);
    u8 hd[12];
    u32 fsize = GetFileSize(h, NULL);
    if (!avi_read(f, 0, hd, 12) || le32(hd) != FCC('R', 'I', 'F', 'F') || le32(hd + 8) != FCC('A', 'V', 'I', ' ')) {
        file_free(f);
        return AVIERR_BADFORMAT;
    }
    u32 end = 8 + le32(hd + 4), movi = 0, movi_end = 0, idx_off = 0, idx_size = 0;
    if (end > fsize || end < 12)
        end = fsize;
    for (u32 p = 12; p + 8 <= end;) {
        if (!avi_read(f, p, hd, 12) && !avi_read(f, p, hd, 8))
            break;
        u32 id = le32(hd), sz = le32(hd + 4);
        if (sz > end - p - 8)
            sz = end - p - 8;
        if (id == FCC('L', 'I', 'S', 'T') && sz >= 4) {
            u32 type = le32(hd + 8);
            if (type == FCC('h', 'd', 'r', 'l') && sz < (1u << 20)) {
                u8 *b = mem_alloc_raw(sz);
                if (b && avi_read(f, p + 12, b, sz - 4))
                    parse_hdrl(f, b, sz - 4);
                mem_free(b);
            } else if (type == FCC('m', 'o', 'v', 'i') && !movi) {
                movi = p + 8;
                movi_end = p + 8 + sz;
            }
        } else if (id == FCC('i', 'd', 'x', '1') && !idx_off) {
            idx_off = p + 8;
            idx_size = sz;
        }
        p += 8 + sz + (sz & 1);
    }
    if (!f->ns || !movi) {
        file_free(f);
        return AVIERR_BADFORMAT;
    }
    u8 *idx = idx_size ? mem_alloc_raw(idx_size) : NULL;
    if (idx && avi_read(f, idx_off, idx, idx_size)) {
        read_idx1(f, idx, idx_size, movi);
        f->info.dwFlags |= AVIFILEINFO_HASINDEX;
    } else
        walk_movi(f, movi + 4, movi_end);
    mem_free(idx);
    u32 maxck = 0;
    for (int k = 0; k < f->ns; k++) {
        struct astream *s = f->s[k];
        u32 ss = s->info.dwSampleSize;
        if (ss && s->n) {                       /* fixed-size samples (audio) */
            s->first = mem_alloc_raw(s->n * sizeof *s->first);
            if (s->first) {
                u32 t = 0;
                for (u32 c = 0; c < s->n; c++) {
                    s->first[c] = t;
                    t += s->ck[c].size / ss;
                }
                s->samples = t;
            }
        }
        if (!s->first)
            s->samples = s->n;
        if (!s->info.dwLength)
            s->info.dwLength = s->samples;
        for (u32 c = 0; c < s->n; c++)
            if (s->ck[c].size > maxck)
                maxck = s->ck[c].size;
        if (!s->info.dwSuggestedBufferSize)
            s->info.dwSuggestedBufferSize = maxck;
        if (s->npc)
            s->info.dwFlags |= AVISTREAMINFO_FORMATCHANGES, s->info.dwFormatChangeCount = s->npc;
    }
    f->info.dwStreams = (DWORD)f->ns;
    f->info.dwCaps = AVIFILECAPS_CANREAD;
    if (!f->info.dwSuggestedBufferSize)
        f->info.dwSuggestedBufferSize = maxck;
    const char *t = "AVI";
    for (int k = 0; t[k]; k++)
        f->info.szFileType[k] = (WCHAR)t[k];
    if (!f->info.dwScale) {
        f->info.dwScale = 1;
        f->info.dwRate = 1;
    }
    *out = f;
    return AVIERR_OK;
}

/* --- the AVIFile functions ---------------------------------------------- */

static LONG init_count;
EXPORT void WINAPI AVIFileInit(void) { InterlockedIncrement(&init_count); }
EXPORT void WINAPI AVIFileExit(void) { InterlockedDecrement(&init_count); }

/* --- other file handlers ------------------------------------------------- */
/* A file that is not RIFF AVI goes to the handler class that
 * HKCR\AVIFile\Extensions\<its extension> names, or to the class the
 * caller gives: the DLL of the class's InprocServer32 key, its
 * DllGetClassObject, an IAVIFile from that factory, and IPersistFile::Load
 * of the file. The DLL stays loaded. */
static int hexval(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" */
static int guid_parse(const char *s, GUID *g)
{
    u8 b[16];
    int n = 0;
    if (*s++ != '{')
        return 0;
    for (int i = 0; i < 36; i++, s++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (*s != '-')
                return 0;
            continue;
        }
        int v = hexval(*s);
        if (v < 0)
            return 0;
        b[n / 2] = (u8)(n & 1 ? b[n / 2] | v : v << 4);
        n++;
    }
    if (*s != '}')
        return 0;
    g->Data1 = (DWORD)b[0] << 24 | (DWORD)b[1] << 16 | (DWORD)b[2] << 8 | b[3];
    g->Data2 = (WORD)(b[4] << 8 | b[5]);
    g->Data3 = (WORD)(b[6] << 8 | b[7]);
    memcpy(g->Data4, b + 8, 8);
    return 1;
}

static void guid_format(const GUID *g, char *s, unsigned n)
{
    snprintf_(s, n, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", (unsigned long)g->Data1, g->Data2, g->Data3,
              g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
}

/* the handler class registered for the file's extension */
static int ext_handler(const char *name, GUID *g)
{
    const char *x = NULL;
    for (const char *p = name; *p; p++)
        if (*p == '.')
            x = p + 1;
        else if (*p == '\\' || *p == '/' || *p == ':')
            x = NULL;
    char key[64], id[64];
    if (!x || !*x || strlen(x) > 16)
        return 0;
    snprintf_(key, sizeof key, "AVIFile\\Extensions\\%s", x);
    LONG n = sizeof id;
    return !RegQueryValueA(HKEY_CLASSES_ROOT, key, id, &n) && guid_parse(id, g);
}

typedef HRESULT(WINAPI *getclass_fn)(REFCLSID, REFIID, void **);

static HRESULT open_with(const char *name, const GUID *cls, UINT mode, PAVIFILE *out)
{
    char id[40], key[96], dll[MAX_PATH];
    guid_format(cls, id, sizeof id);
    snprintf_(key, sizeof key, "CLSID\\%s\\InprocServer32", id);
    LONG n = sizeof dll;
    if (RegQueryValueA(HKEY_CLASSES_ROOT, key, dll, &n) || !dll[0])
        return REGDB_E_CLASSNOTREG;
    HMODULE m = LoadLibraryA(dll);
    getclass_fn get = m ? (getclass_fn)(void *)GetProcAddress(m, "DllGetClassObject") : NULL;
    if (!get) {
        if (m)
            FreeLibrary(m);
        return REGDB_E_CLASSNOTREG;
    }
    IClassFactory *cf;
    HRESULT r = get(cls, &IID_IClassFactory_, (void **)&cf);
    if (r != S_OK)
        return r;
    IAVIFile *f = NULL;
    r = cf->lpVtbl->CreateInstance(cf, NULL, &IID_IAVIFile, (void **)&f);
    cf->lpVtbl->Release(cf);
    if (r != S_OK)
        return r;
    IPersistFile *pf;
    r = f->lpVtbl->QueryInterface(f, &IID_IPersistFile_, (void **)&pf);
    if (r == S_OK) {
        WCHAR w[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, name, -1, w, MAX_PATH);
        r = pf->lpVtbl->Load(pf, w, mode);
        pf->lpVtbl->Release(pf);
    }
    if (r != S_OK) {
        f->lpVtbl->Release(f);
        return r;
    }
    *out = f;
    return AVIERR_OK;
}

EXPORT HRESULT WINAPI AVIFileOpenA(PAVIFILE *out, LPCSTR name, UINT mode, LPCLSID handler)
{
    if (!out || !name)
        return AVIERR_BADPARAM;
    *out = NULL;
    if (mode & (OF_WRITE | OF_READWRITE | OF_CREATE))
        return AVIERR_READONLY;
    if (handler && !same(handler, &CLSID_AVIFile))
        return open_with(name, handler, mode, out);
    struct afile *f;
    HRESULT r = open_file(name, &f);
    if (r == AVIERR_OK)
        *out = (PAVIFILE)f;
    GUID g;
    if (r == AVIERR_BADFORMAT && !handler && ext_handler(name, &g) && !same(&g, &CLSID_AVIFile)) {
        HRESULT r2 = open_with(name, &g, mode, out);
        if (r2 != REGDB_E_CLASSNOTREG)
            r = r2;
    }
    return r;
}

static int to_ansi(LPCWSTR w, char *a, int n)
{
    return w && WideCharToMultiByte(CP_ACP, 0, w, -1, a, n, NULL, NULL) > 0;
}

EXPORT HRESULT WINAPI AVIFileOpenW(PAVIFILE *out, LPCWSTR name, UINT mode, LPCLSID handler)
{
    char a[MAX_PATH];
    if (!to_ansi(name, a, sizeof a))
        return AVIERR_BADPARAM;
    return AVIFileOpenA(out, a, mode, handler);
}

EXPORT ULONG WINAPI AVIFileAddRef(PAVIFILE f) { return f ? IAVIFile_AddRef(f) : 0; }
EXPORT ULONG WINAPI AVIFileRelease(PAVIFILE f) { return f ? IAVIFile_Release(f) : 0; }
EXPORT HRESULT WINAPI AVIFileInfoW(PAVIFILE f, LPAVIFILEINFOW fi, LONG n) { return f ? IAVIFile_Info(f, fi, n) : AVIERR_BADHANDLE; }

EXPORT HRESULT WINAPI AVIFileInfoA(PAVIFILE f, LPAVIFILEINFOA fi, LONG n)
{
    AVIFILEINFOW w;
    if (!f || !fi)
        return AVIERR_BADPARAM;
    HRESULT r = IAVIFile_Info(f, &w, sizeof w);
    if (r != AVIERR_OK)
        return r;
    AVIFILEINFOA a;
    memcpy(&a, &w, (unsigned)((u8 *)&w.szFileType - (u8 *)&w));
    WideCharToMultiByte(CP_ACP, 0, w.szFileType, -1, a.szFileType, sizeof a.szFileType, NULL, NULL);
    memcpy(fi, &a, (unsigned)(n < (LONG)sizeof a ? n : (LONG)sizeof a));
    return n < (LONG)sizeof a ? AVIERR_BUFFERTOOSMALL : AVIERR_OK;
}

EXPORT HRESULT WINAPI AVIFileGetStream(PAVIFILE f, PAVISTREAM *s, DWORD type, LONG n)
{
    return f ? IAVIFile_GetStream(f, s, type, n) : AVIERR_BADHANDLE;
}
EXPORT HRESULT WINAPI AVIFileCreateStreamW(PAVIFILE f, PAVISTREAM *s, AVISTREAMINFOW *si)
{
    return f ? IAVIFile_CreateStream(f, s, si) : AVIERR_BADHANDLE;
}
EXPORT HRESULT WINAPI AVIFileCreateStreamA(PAVIFILE f, PAVISTREAM *s, AVISTREAMINFOA *si)
{
    if (s)
        *s = NULL;
    return AVIERR_READONLY;
}
EXPORT HRESULT WINAPI AVIFileWriteData(PAVIFILE f, DWORD id, LPVOID d, LONG n) { return f ? IAVIFile_WriteData(f, id, d, n) : AVIERR_BADHANDLE; }
EXPORT HRESULT WINAPI AVIFileReadData(PAVIFILE f, DWORD id, LPVOID d, LONG *n) { return f ? IAVIFile_ReadData(f, id, d, n) : AVIERR_BADHANDLE; }
EXPORT HRESULT WINAPI AVIFileEndRecord(PAVIFILE f) { return f ? IAVIFile_EndRecord(f) : AVIERR_BADHANDLE; }

/* --- the AVIStream functions -------------------------------------------- */

EXPORT ULONG WINAPI AVIStreamAddRef(PAVISTREAM s) { return s ? IAVIStream_AddRef(s) : 0; }
EXPORT ULONG WINAPI AVIStreamRelease(PAVISTREAM s) { return s ? IAVIStream_Release(s) : 0; }
EXPORT HRESULT WINAPI AVIStreamInfoW(PAVISTREAM s, LPAVISTREAMINFOW si, LONG n) { return s ? IAVIStream_Info(s, si, n) : AVIERR_BADHANDLE; }

EXPORT HRESULT WINAPI AVIStreamInfoA(PAVISTREAM s, LPAVISTREAMINFOA si, LONG n)
{
    AVISTREAMINFOW w;
    if (!s || !si)
        return AVIERR_BADPARAM;
    HRESULT r = IAVIStream_Info(s, &w, sizeof w);
    if (r != AVIERR_OK)
        return r;
    AVISTREAMINFOA a;
    memcpy(&a, &w, (unsigned)((u8 *)&w.szName - (u8 *)&w));
    WideCharToMultiByte(CP_ACP, 0, w.szName, -1, a.szName, sizeof a.szName, NULL, NULL);
    memcpy(si, &a, (unsigned)(n < (LONG)sizeof a ? n : (LONG)sizeof a));
    return n < (LONG)sizeof a ? AVIERR_BUFFERTOOSMALL : AVIERR_OK;
}

EXPORT LONG WINAPI AVIStreamFindSample(PAVISTREAM s, LONG pos, LONG flags) { return s ? IAVIStream_FindSample(s, pos, flags) : -1; }
EXPORT HRESULT WINAPI AVIStreamReadFormat(PAVISTREAM s, LONG pos, LPVOID f, LONG *n) { return s ? IAVIStream_ReadFormat(s, pos, f, n) : AVIERR_BADHANDLE; }
EXPORT HRESULT WINAPI AVIStreamSetFormat(PAVISTREAM s, LONG pos, LPVOID f, LONG n) { return s ? IAVIStream_SetFormat(s, pos, f, n) : AVIERR_BADHANDLE; }
EXPORT HRESULT WINAPI AVIStreamReadData(PAVISTREAM s, DWORD fcc, LPVOID d, LONG *n) { return s ? IAVIStream_ReadData(s, fcc, d, n) : AVIERR_BADHANDLE; }
EXPORT HRESULT WINAPI AVIStreamWriteData(PAVISTREAM s, DWORD fcc, LPVOID d, LONG n) { return s ? IAVIStream_WriteData(s, fcc, d, n) : AVIERR_BADHANDLE; }

EXPORT HRESULT WINAPI AVIStreamRead(PAVISTREAM s, LONG start, LONG n, LPVOID buf, LONG size, LONG *bytes, LONG *samples)
{
    if (!s) {
        if (bytes) *bytes = 0;
        if (samples) *samples = 0;
        return AVIERR_BADHANDLE;
    }
    return IAVIStream_Read(s, start, n, buf, size, bytes, samples);
}

EXPORT HRESULT WINAPI AVIStreamWrite(PAVISTREAM s, LONG st, LONG n, LPVOID b, LONG sz, DWORD f, LONG *w, LONG *wb)
{
    return s ? IAVIStream_Write(s, st, n, b, sz, f, w, wb) : AVIERR_BADHANDLE;
}

static int info(PAVISTREAM s, AVISTREAMINFOW *si)
{
    return s && IAVIStream_Info(s, si, sizeof *si) == AVIERR_OK;
}

EXPORT LONG WINAPI AVIStreamStart(PAVISTREAM s)
{
    AVISTREAMINFOW si;
    return info(s, &si) ? (LONG)si.dwStart : 0;
}

EXPORT LONG WINAPI AVIStreamLength(PAVISTREAM s)
{
    AVISTREAMINFOW si;
    return info(s, &si) ? (LONG)si.dwLength : 0;
}

/* times in milliseconds; streams faster than 1000 samples a second
 * round up, so that the time of a sample maps back to it */
EXPORT LONG WINAPI AVIStreamSampleToTime(PAVISTREAM s, LONG n)
{
    AVISTREAMINFOW si;
    if (!info(s, &si) || !si.dwRate || !si.dwScale)
        return -1;
    if (n < (LONG)si.dwStart)
        n = (LONG)si.dwStart;
    if (n > (LONG)(si.dwStart + si.dwLength))
        n = (LONG)(si.dwStart + si.dwLength);
    u64 t = (u64)(u32)n * si.dwScale * 1000;
    if (si.dwRate / si.dwScale >= 1000)
        t += si.dwRate - 1;
    return (LONG)(t / si.dwRate);
}

EXPORT LONG WINAPI AVIStreamTimeToSample(PAVISTREAM s, LONG ms)
{
    AVISTREAMINFOW si;
    if (!info(s, &si) || !si.dwRate || !si.dwScale || ms < 0)
        return -1;
    u64 d = (u64)si.dwScale * 1000, t = (u64)si.dwRate * (u32)ms;
    if (si.dwRate / si.dwScale < 1000)
        t += 0;
    else
        t += d - 1;
    LONG n = (LONG)(t / d);
    if (n < (LONG)si.dwStart)
        n = (LONG)si.dwStart;
    if (n > (LONG)(si.dwStart + si.dwLength))
        n = (LONG)(si.dwStart + si.dwLength);
    return n;
}

EXPORT HRESULT WINAPI AVIStreamBeginStreaming(PAVISTREAM s, LONG start, LONG end, LONG rate) { return AVIERR_OK; }
EXPORT HRESULT WINAPI AVIStreamEndStreaming(PAVISTREAM s) { return AVIERR_OK; }

EXPORT HRESULT WINAPI AVIStreamOpenFromFileA(PAVISTREAM *out, LPCSTR name, DWORD type, LONG n, UINT mode, CLSID *h)
{
    PAVIFILE f;
    if (!out)
        return AVIERR_BADPARAM;
    *out = NULL;
    HRESULT r = AVIFileOpenA(&f, name, mode, h);
    if (r != AVIERR_OK)
        return r;
    r = AVIFileGetStream(f, out, type, n);
    AVIFileRelease(f);
    return r;
}

EXPORT HRESULT WINAPI AVIStreamOpenFromFileW(PAVISTREAM *out, LPCWSTR name, DWORD type, LONG n, UINT mode, CLSID *h)
{
    char a[MAX_PATH];
    if (!to_ansi(name, a, sizeof a))
        return AVIERR_BADPARAM;
    return AVIStreamOpenFromFileA(out, a, type, n, mode, h);
}

EXPORT HRESULT WINAPI AVIStreamCreate(PAVISTREAM *out, LONG a, LONG b, CLSID *h)
{
    if (out)
        *out = NULL;
    return AVIERR_UNSUPPORTED;
}

EXPORT PGETFRAME WINAPI AVIStreamGetFrameOpen(PAVISTREAM s, LPBITMAPINFOHEADER want)
{
    if (!s)
        return NULL;
    PGETFRAME g = NULL;
    if (((IAVIStream *)s)->lpVtbl != &stream_vt) {
        /* a stream of another handler: its own IGetFrame, if it has one */
        if (s->lpVtbl->QueryInterface(s, &IID_IGetFrame, (void **)&g) != S_OK)
            return NULL;
    } else {
        g = getframe_new((struct astream *)s);
    }
    if (g && IGetFrame_SetFormat(g, want, NULL, 0, 0, -1, -1) != AVIERR_OK) {
        IGetFrame_Release(g);
        g = NULL;
    }
    return g;
}

EXPORT LPVOID WINAPI AVIStreamGetFrame(PGETFRAME g, LONG pos) { return g ? IGetFrame_GetFrame(g, pos) : (LPVOID)NULL; }
EXPORT HRESULT WINAPI AVIStreamGetFrameClose(PGETFRAME g)
{
    if (g)
        IGetFrame_Release(g);
    return AVIERR_OK;
}

/* --- what a player does not need: writing, saving, editing ---------------- */

EXPORT HRESULT WINAPI AVIMakeCompressedStream(PAVISTREAM *out, PAVISTREAM s, AVICOMPRESSOPTIONS *o, CLSID *h)
{
    if (out)
        *out = NULL;
    return AVIERR_UNSUPPORTED;
}
EXPORT HRESULT CDECL AVISaveA(LPCSTR f, CLSID *h, AVISAVECALLBACK cb, int n, PAVISTREAM s, LPAVICOMPRESSOPTIONS o, ...) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT CDECL AVISaveW(LPCWSTR f, CLSID *h, AVISAVECALLBACK cb, int n, PAVISTREAM s, LPAVICOMPRESSOPTIONS o, ...) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI AVISaveVA(LPCSTR f, CLSID *h, AVISAVECALLBACK cb, int n, PAVISTREAM *s, LPAVICOMPRESSOPTIONS *o) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI AVISaveVW(LPCWSTR f, CLSID *h, AVISAVECALLBACK cb, int n, PAVISTREAM *s, LPAVICOMPRESSOPTIONS *o) { return AVIERR_UNSUPPORTED; }
EXPORT INT_PTR WINAPI AVISaveOptions(HWND w, UINT f, int n, PAVISTREAM *s, LPAVICOMPRESSOPTIONS *o) { return FALSE; }
EXPORT HRESULT WINAPI AVISaveOptionsFree(int n, LPAVICOMPRESSOPTIONS *o) { return AVIERR_OK; }

static const char filter[] = "Audio-Video Interleaved (*.avi)\0*.avi\0All files (*.*)\0*.*\0";
EXPORT HRESULT WINAPI AVIBuildFilterA(LPSTR out, LONG n, BOOL saving)
{
    if (!out || n < (LONG)sizeof filter)
        return AVIERR_BUFFERTOOSMALL;
    memcpy(out, filter, sizeof filter);
    return AVIERR_OK;
}
EXPORT HRESULT WINAPI AVIBuildFilterW(LPWSTR out, LONG n, BOOL saving)
{
    if (!out || n < (LONG)sizeof filter)
        return AVIERR_BUFFERTOOSMALL;
    for (unsigned i = 0; i < sizeof filter; i++)
        out[i] = (WCHAR)filter[i];
    return AVIERR_OK;
}

EXPORT HRESULT WINAPI AVIMakeFileFromStreams(PAVIFILE *f, int n, PAVISTREAM *s)
{
    if (f)
        *f = NULL;
    return AVIERR_UNSUPPORTED;
}
EXPORT HRESULT WINAPI AVIMakeStreamFromClipboard(UINT cf, HANDLE h, PAVISTREAM *s)
{
    if (s)
        *s = NULL;
    return AVIERR_UNSUPPORTED;
}
EXPORT HRESULT WINAPI AVIPutFileOnClipboard(PAVIFILE f) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI AVIGetFromClipboard(PAVIFILE *f)
{
    if (f)
        *f = NULL;
    return AVIERR_NODATA;
}
EXPORT HRESULT WINAPI AVIClearClipboard(void) { return AVIERR_OK; }
EXPORT HRESULT WINAPI CreateEditableStream(PAVISTREAM *e, PAVISTREAM s)
{
    if (e)
        *e = NULL;
    return AVIERR_UNSUPPORTED;
}
EXPORT HRESULT WINAPI EditStreamCut(PAVISTREAM s, LONG *a, LONG *n, PAVISTREAM *r) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI EditStreamCopy(PAVISTREAM s, LONG *a, LONG *n, PAVISTREAM *r) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI EditStreamPaste(PAVISTREAM s, LONG *a, LONG *n, PAVISTREAM p, LONG b, LONG e) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI EditStreamClone(PAVISTREAM s, PAVISTREAM *r) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI EditStreamSetNameA(PAVISTREAM s, LPCSTR n) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI EditStreamSetNameW(PAVISTREAM s, LPCWSTR n) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI EditStreamSetInfoA(PAVISTREAM s, LPAVISTREAMINFOA i, LONG n) { return AVIERR_UNSUPPORTED; }
EXPORT HRESULT WINAPI EditStreamSetInfoW(PAVISTREAM s, LPAVISTREAMINFOW i, LONG n) { return AVIERR_UNSUPPORTED; }

/* --- the COM class (CLSID_AVIFile), for CoCreateInstance -------------------- */

static HRESULT WINAPI cf_qi(IClassFactory *i, REFIID id, void **out)
{
    if (same(id, &IID_IUnknown_) || same(id, &IID_IClassFactory_)) {
        *out = i;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI cf_addref(IClassFactory *i) { return 2; }
static ULONG WINAPI cf_release(IClassFactory *i) { return 1; }
/* an AVIFile object made by COM has no file until it is opened through
 * IPersistFile, which we do not offer */
static HRESULT WINAPI cf_create(IClassFactory *i, IUnknown *outer, REFIID id, void **out)
{
    *out = NULL;
    return outer ? CLASS_E_NOAGGREGATION : E_NOINTERFACE;
}
static HRESULT WINAPI cf_lock(IClassFactory *i, BOOL l)
{
    if (l)
        InterlockedIncrement(&dll_refs);
    else
        InterlockedDecrement(&dll_refs);
    return S_OK;
}
static IClassFactoryVtbl cf_vt = { cf_qi, cf_addref, cf_release, cf_create, cf_lock };
static IClassFactory factory = { &cf_vt };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID id, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!same(c, &CLSID_AVIFile))
        return CLASS_E_CLASSNOTAVAILABLE;
    return cf_qi(&factory, id, out);
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return dll_refs ? S_FALSE : S_OK; }

/* Windows 98's AVIFIL32 also exports the ANSI functions under their plain
 * names (AVIFileInfo is AVIFileInfoA, and so on), from before the A/W
 * split. Programs that load the DLL themselves ask for those names: the
 * video player of Age of Wonders (Delphi) gives up on the DLL when
 * GetProcAddress misses one. */
__asm__(".section .drectve\n"
        ".ascii \" -export:AVIFileOpen=AVIFileOpenA@16\"\n"
        ".ascii \" -export:AVIFileInfo=AVIFileInfoA@12\"\n"
        ".ascii \" -export:AVIFileCreateStream=AVIFileCreateStreamA@12\"\n"
        ".ascii \" -export:AVIStreamInfo=AVIStreamInfoA@12\"\n"
        ".ascii \" -export:AVIStreamOpenFromFile=AVIStreamOpenFromFileA@24\"\n"
        ".ascii \" -export:AVISave=AVISaveA\"\n"
        ".ascii \" -export:AVISaveV=AVISaveVA@24\"\n"
        ".ascii \" -export:AVIBuildFilter=AVIBuildFilterA@12\"\n"
        ".ascii \" -export:EditStreamSetName=EditStreamSetNameA@8\"\n"
        ".ascii \" -export:EditStreamSetInfo=EditStreamSetInfoA@12\"\n"
        ".text\n");
