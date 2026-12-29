/* The file and memory streams of our DirectMusic DLLs: IStream plus
 * IDirectMusicGetLoader, so that an object being loaded can load the
 * objects it refers to. Read only.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dm.h"

/* A plain IStream may have no loader. Always leave NULL on failure. */
HRESULT stream_loader(IStream *src, IDirectMusicLoader **out)
{
    *out = NULL;
    if (!src)
        return DMUS_E_NOT_FOUND;
    IDirectMusicGetLoader *gl;
    HRESULT hr = IStream_QueryInterface(src, &IID_IDirectMusicGetLoader, (void **)&gl);
    if (FAILED(hr))
        return hr;
    hr = IDirectMusicGetLoader_GetLoader(gl, out);
    IDirectMusicGetLoader_Release(gl);
    if (FAILED(hr))
        *out = NULL;
    return *out ? S_OK : FAILED(hr) ? hr : DMUS_E_NOT_FOUND;
}

struct stream {
    IStream iface;
    IDirectMusicGetLoader gl;
    LONG ref;
    IDirectMusicLoader *loader;
    HANDLE file;                        /* a file stream */
    const u8 *mem;                      /* a memory stream */
    u64 size, pos;
    char path[MAX_PATH];
};

static struct stream *st(IStream *t) { return (struct stream *)t; }

static const struct com_if s_ifs[] = {
    { &IID_IStream, 0 }, { &IID_ISequentialStream, 0 }, { &IID_IDirectMusicGetLoader, offsetof(struct stream, gl) },
    { NULL, 0 },
};
static void s_end(struct stream *s)
{
    if (s->file != INVALID_HANDLE_VALUE)
        CloseHandle(s->file);
    com_drop(s->loader);
}
COM_OBJECT(s, IStream, struct stream)

static HRESULT WINAPI s_read(IStream *t, void *d, ULONG n, ULONG *got)
{
    struct stream *s = st(t);
    ULONG k = 0;
    if (s->mem) {
        u64 left = s->pos < s->size ? s->size - s->pos : 0;
        k = n < left ? n : (ULONG)left;
        memcpy(d, s->mem + s->pos, k);
        s->pos += k;
    } else {
        DWORD r = 0;
        if (!ReadFile(s->file, d, n, &r, NULL))
            r = 0;
        k = r;
        s->pos += k;
    }
    if (got)
        *got = k;
    return k == n ? S_OK : S_FALSE;
}
static HRESULT WINAPI s_write(IStream *t, const void *d, ULONG n, ULONG *put)
{
    if (put)
        *put = 0;
    return STG_E_ACCESSDENIED;
}
static HRESULT WINAPI s_seek(IStream *t, LARGE_INTEGER m, DWORD how, ULARGE_INTEGER *np)
{
    struct stream *s = st(t);
    LONGLONG base = how == STREAM_SEEK_SET ? 0 : how == STREAM_SEEK_CUR ? (LONGLONG)s->pos : (LONGLONG)s->size;
    if (how > STREAM_SEEK_END)
        return STG_E_INVALIDFUNCTION;
    LONGLONG to = base + m.QuadPart;
    if (to < 0)
        return STG_E_INVALIDFUNCTION;
    if (!s->mem && SetFilePointer(s->file, (LONG)to, NULL, FILE_BEGIN) == 0xFFFFFFFF)
        return STG_E_INVALIDFUNCTION;
    s->pos = (u64)to;
    if (np)
        np->QuadPart = s->pos;
    return S_OK;
}
static HRESULT WINAPI s_setsize(IStream *t, ULARGE_INTEGER n) { return STG_E_ACCESSDENIED; }
static HRESULT WINAPI s_copyto(IStream *t, IStream *d, ULARGE_INTEGER n, ULARGE_INTEGER *r, ULARGE_INTEGER *w) { return E_NOTIMPL; }
static HRESULT WINAPI s_commit(IStream *t, DWORD f) { return S_OK; }
static HRESULT WINAPI s_revert(IStream *t) { return S_OK; }
static HRESULT WINAPI s_lock(IStream *t, ULARGE_INTEGER o, ULARGE_INTEGER n, DWORD l) { return STG_E_INVALIDFUNCTION; }
static HRESULT WINAPI s_unlock(IStream *t, ULARGE_INTEGER o, ULARGE_INTEGER n, DWORD l) { return STG_E_INVALIDFUNCTION; }
static HRESULT WINAPI s_stat(IStream *t, STATSTG *ss, DWORD f)
{
    struct stream *s = st(t);
    if (!ss)
        return E_POINTER;
    memset(ss, 0, sizeof *ss);
    ss->type = STGTY_STREAM;
    ss->cbSize.QuadPart = s->size;
    return S_OK;
}
static HRESULT WINAPI s_clone(IStream *t, IStream **o)
{
    struct stream *s = st(t);
    if (!o)
        return E_POINTER;
    HRESULT hr = stream_new(s->loader, s->mem ? NULL : s->path, s->mem, s->size, o);
    if (hr == S_OK) {
        LARGE_INTEGER p = { .QuadPart = (LONGLONG)s->pos };
        IStream_Seek(*o, p, STREAM_SEEK_SET, NULL);
    }
    return hr;
}
static const IStreamVtbl stream_vt = {
    s_qi, s_addref, s_release, s_read, s_write, s_seek, s_setsize, s_copyto, s_commit, s_revert, s_lock,
    s_unlock, s_stat, s_clone,
};

COM_FACE(g, IDirectMusicGetLoader, s, struct stream, gl)
static HRESULT WINAPI g_get(IDirectMusicGetLoader *t, IDirectMusicLoader **l)
{
    if (!l)
        return E_POINTER;
    *l = com_ref(OBJ(struct stream, gl, t)->loader);
    return *l ? S_OK : E_NOINTERFACE;
}
static const IDirectMusicGetLoaderVtbl getloader_vt = { g_qi, g_addref, g_release, g_get };

HRESULT stream_new(IDirectMusicLoader *l, const char *path, const u8 *mem, u64 size, IStream **out)
{
    *out = NULL;
    struct stream *s = mem_alloc(sizeof *s);
    if (!s)
        return E_OUTOFMEMORY;
    s->iface.lpVtbl = (IStreamVtbl *)&stream_vt;
    s->gl.lpVtbl = (IDirectMusicGetLoaderVtbl *)&getloader_vt;
    s->ref = 1;
    s->file = INVALID_HANDLE_VALUE;
    if (path) {
        s->file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (s->file == INVALID_HANDLE_VALUE) {
            mem_free(s);
            return DMUS_E_LOADER_FAILEDOPEN;
        }
        DWORD n = GetFileSize(s->file, NULL);
        s->size = n == 0xFFFFFFFF ? 0 : n;
        strncpy_(s->path, path, sizeof s->path);
    } else {
        s->mem = mem;
        s->size = size;
    }
    s->loader = com_ref(l);
    com_add();
    *out = &s->iface;
    return S_OK;
}

