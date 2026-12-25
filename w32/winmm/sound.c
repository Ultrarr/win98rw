/* PlaySound and sndPlaySound (through waveOut), and buffered mmio file
 * I/O with RIFF chunk helpers (games read their .WAV files with it).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../lib/advreg.h"
#include "../lib/ahead.h"

/* --------------------------------------------------------------- mmio */

#define MMIO_BUF 8192

struct mmio {
    MMIOINFO i;                         /* buffer pointers as the program sees them */
    HANDLE f;                           /* disk file, or INVALID_HANDLE_VALUE for memory */
    LONG size;                          /* memory file: its length */
    int direct;                         /* no buffer: the file's own position moves with each call */
    char own[MMIO_BUF];
};

static struct mmio *mm(HMMIO h) { return (struct mmio *)h; }
static LONG pos_of(struct mmio *m) { return m->i.lBufOffset + (LONG)(m->i.pchNext - m->i.pchBuffer); }
static int is_mem(struct mmio *m) { return m->i.fccIOProc == FOURCC_MEM; }

static int flush(struct mmio *m)
{
    if (is_mem(m) || !(m->i.dwFlags & MMIO_DIRTY))
        return 1;
    DWORD n = (DWORD)(m->i.pchNext - m->i.pchBuffer), w = 0;
    SetFilePointer(m->f, m->i.lBufOffset, NULL, FILE_BEGIN);
    m->i.dwFlags &= ~MMIO_DIRTY;
    return WriteFile(m->f, m->i.pchBuffer, n, &w, NULL) && w == n;
}

/* the buffer starts at position p, empty */
static void restart(struct mmio *m, LONG p)
{
    m->i.lBufOffset = p;
    m->i.pchNext = m->i.pchEndRead = m->i.pchBuffer;
    m->i.lDiskOffset = p;
}

static void own_buffer(struct mmio *m, LONG p)
{
    m->direct = 0;
    m->i.pchBuffer = m->own;
    m->i.cchBuffer = MMIO_BUF;
    m->i.pchEndWrite = m->own + MMIO_BUF;
    restart(m, p);
}

static LONG fill(struct mmio *m)        /* reads the next block at the current position */
{
    if (is_mem(m))
        return (LONG)(m->i.pchEndRead - m->i.pchNext);
    flush(m);
    restart(m, pos_of(m));
    DWORD got = 0;
    SetFilePointer(m->f, m->i.lBufOffset, NULL, FILE_BEGIN);
    if (!ReadFile(m->f, m->i.pchBuffer, (DWORD)m->i.cchBuffer, &got, NULL))
        got = 0;
    m->i.pchEndRead = m->i.pchBuffer + got;
    m->i.lDiskOffset = m->i.lBufOffset + (LONG)got;
    return (LONG)got;
}

/* Without a name adwInfo[0] is an open file, taken from its present
 * position (Rally's music does this). As in Windows 98 SE it is not checked
 * here, it has a buffer only with MMIO_ALLOCBUF, and mmioClose with
 * MMIO_FHOPEN leaves it open. A file opened by name always has our buffer. */
EXPORT HMMIO WINAPI mmioOpenA(LPSTR name, LPMMIOINFO info, DWORD flags)
{
    if (flags & (MMIO_PARSE | MMIO_EXIST | MMIO_DELETE | MMIO_GETTEMP)) {
        if (flags & MMIO_DELETE)
            return DeleteFileA(name) ? (HMMIO)1 : NULL;
        if (flags & MMIO_EXIST)
            return GetFileAttributesA(name) != INVALID_FILE_ATTRIBUTES ? (HMMIO)1 : NULL;
        if (info)
            info->wErrorRet = MMIOERR_CANNOTOPEN;
        return NULL;
    }
    struct mmio *m = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *m);
    if (!m)
        return NULL;
    if (info && info->fccIOProc == FOURCC_MEM) {
        if (!info->pchBuffer || info->cchBuffer <= 0) {
            HeapFree(GetProcessHeap(), 0, m);
            info->wErrorRet = MMIOERR_OUTOFMEMORY;
            return NULL;
        }
        m->f = INVALID_HANDLE_VALUE;
        m->i.fccIOProc = FOURCC_MEM;
        m->i.pchBuffer = info->pchBuffer;
        m->i.cchBuffer = info->cchBuffer;
        m->size = info->cchBuffer;
        m->i.pchNext = m->i.pchBuffer;
        m->i.pchEndRead = m->i.pchEndWrite = m->i.pchBuffer + m->size;
    } else {
        DWORD acc = (flags & 3) == MMIO_WRITE ? GENERIC_WRITE : (flags & 3) == MMIO_READWRITE ?
                    GENERIC_READ | GENERIC_WRITE : GENERIC_READ;
        m->f = !name ? (HANDLE)(info ? info->adwInfo[0] : 0) :
               CreateFileA(name, acc, FILE_SHARE_READ, NULL, flags & MMIO_CREATE ? CREATE_ALWAYS : OPEN_EXISTING, 0, NULL);
        if (name && m->f == INVALID_HANDLE_VALUE) {
            HeapFree(GetProcessHeap(), 0, m);
            if (info)
                info->wErrorRet = MMIOERR_FILENOTFOUND;
            return NULL;
        }
        m->i.fccIOProc = FOURCC_DOS;
        m->i.adwInfo[0] = (DWORD)m->f;
        LONG at = name ? 0 : (LONG)SetFilePointer(m->f, 0, NULL, FILE_CURRENT);
        if (at < 0)
            at = 0;
        if (name || flags & MMIO_ALLOCBUF)
            own_buffer(m, at);
        else {
            m->direct = 1;
            restart(m, at);
        }
    }
    m->i.dwFlags = flags & (3 | MMIO_ALLOCBUF);
    m->i.hmmio = (HMMIO)m;
    if (info)
        info->wErrorRet = 0;
    return (HMMIO)m;
}

EXPORT HMMIO WINAPI mmioOpenW(LPWSTR name, LPMMIOINFO info, DWORD flags)
{
    char a[MAX_PATH];
    if (name)
        ansi_from(a, name, sizeof a);
    return mmioOpenA(name ? a : NULL, info, flags);
}

EXPORT MMRESULT WINAPI mmioClose(HMMIO h, UINT flags)
{
    struct mmio *m = mm(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    flush(m);
    if (!is_mem(m) && !(flags & MMIO_FHOPEN))
        CloseHandle(m->f);
    HeapFree(GetProcessHeap(), 0, m);
    return MMSYSERR_NOERROR;
}

EXPORT LONG WINAPI mmioRead(HMMIO h, HPSTR buf, LONG n)
{
    struct mmio *m = mm(h);
    if (!m || n < 0)
        return -1;
    LONG done = 0;
    if (m->direct) {
        DWORD got;
        LONG p = pos_of(m);
        SetFilePointer(m->f, p, NULL, FILE_BEGIN);
        if (!ReadFile(m->f, buf, (DWORD)n, &got, NULL))
            return -1;
        restart(m, p + (LONG)got);
        return (LONG)got;
    }
    while (done < n) {
        LONG a = (LONG)(m->i.pchEndRead - m->i.pchNext);
        if (a <= 0 && (is_mem(m) || (a = fill(m)) <= 0))
            break;
        if (a > n - done)
            a = n - done;
        memcpy(buf + done, m->i.pchNext, (unsigned)a);
        m->i.pchNext += a;
        done += a;
    }
    return done;
}

EXPORT LONG WINAPI mmioWrite(HMMIO h, const char *buf, LONG n)
{
    struct mmio *m = mm(h);
    if (!m || n < 0)
        return -1;
    if (is_mem(m)) {
        LONG a = (LONG)(m->i.pchEndWrite - m->i.pchNext);
        if (a > n)
            a = n;
        memcpy(m->i.pchNext, buf, (unsigned)a);
        m->i.pchNext += a;
        return a;
    }
    flush(m);
    LONG p = pos_of(m);
    DWORD w = 0;
    SetFilePointer(m->f, p, NULL, FILE_BEGIN);
    if (!WriteFile(m->f, buf, (DWORD)n, &w, NULL))
        return -1;
    restart(m, p + (LONG)w);
    return (LONG)w;
}

EXPORT LONG WINAPI mmioSeek(HMMIO h, LONG off, int origin)
{
    struct mmio *m = mm(h);
    if (!m)
        return -1;
    LONG p = pos_of(m), end;
    if (is_mem(m))
        end = m->size;
    else {
        flush(m);
        end = (LONG)GetFileSize(m->f, NULL);
        if (m->i.lDiskOffset > end)
            end = m->i.lDiskOffset;
    }
    LONG np = origin == SEEK_SET ? off : origin == SEEK_CUR ? p + off : origin == SEEK_END ? end + off : -1;
    if (np < 0 || (is_mem(m) && np > end))
        return -1;
    if (np >= m->i.lBufOffset && np <= m->i.lBufOffset + (LONG)(m->i.pchEndRead - m->i.pchBuffer))
        m->i.pchNext = m->i.pchBuffer + (np - m->i.lBufOffset);
    else
        restart(m, np);
    if (m->direct)
        SetFilePointer(m->f, np, NULL, FILE_BEGIN);
    return np;
}

EXPORT MMRESULT WINAPI mmioGetInfo(HMMIO h, LPMMIOINFO info, UINT flags)
{
    struct mmio *m = mm(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (!info)
        return MMSYSERR_INVALPARAM;
    *info = m->i;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mmioSetInfo(HMMIO h, LPCMMIOINFO info, UINT flags)
{
    struct mmio *m = mm(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (!info)
        return MMSYSERR_INVALPARAM;
    if (info->pchNext >= m->i.pchBuffer && info->pchNext <= m->i.pchBuffer + m->i.cchBuffer)
        m->i.pchNext = info->pchNext;
    if (info->pchEndRead > m->i.pchEndRead && info->pchEndRead <= m->i.pchBuffer + m->i.cchBuffer)
        m->i.pchEndRead = info->pchEndRead;
    m->i.dwFlags = (m->i.dwFlags & ~MMIO_DIRTY) | (info->dwFlags & MMIO_DIRTY);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mmioAdvance(HMMIO h, LPMMIOINFO info, UINT flags)
{
    struct mmio *m = mm(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (m->direct)
        return MMIOERR_UNBUFFERED;
    if (info)
        mmioSetInfo(h, info, 0);
    if (!is_mem(m)) {
        if (flags & MMIO_WRITE) {
            m->i.dwFlags |= MMIO_DIRTY;
            if (!flush(m))
                return MMIOERR_CANNOTWRITE;
            restart(m, pos_of(m));
        } else                          /* MMIO_READ is 0 */
            fill(m);
    }
    if (info)
        *info = m->i;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mmioFlush(HMMIO h, UINT flags)
{
    struct mmio *m = mm(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    return flush(m) ? MMSYSERR_NOERROR : MMIOERR_CANNOTWRITE;
}

EXPORT MMRESULT WINAPI mmioSetBuffer(HMMIO h, LPSTR buf, LONG n, UINT flags)
{
    struct mmio *m = mm(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (m->direct && n > 0)             /* any other keeps the buffer it has */
        own_buffer(m, pos_of(m));
    return MMSYSERR_NOERROR;
}

EXPORT FOURCC WINAPI mmioStringToFOURCCA(LPCSTR s, UINT flags)
{
    char c[4] = { ' ', ' ', ' ', ' ' };
    for (int i = 0; i < 4 && s && s[i]; i++)
        c[i] = (flags & MMIO_TOUPPER) && s[i] >= 'a' && s[i] <= 'z' ? (char)(s[i] - 32) : s[i];
    return mmioFOURCC(c[0], c[1], c[2], c[3]);
}

EXPORT FOURCC WINAPI mmioStringToFOURCCW(LPCWSTR s, UINT flags)
{
    char a[5];
    ansi_from(a, s ? s : L"", sizeof a);
    return mmioStringToFOURCCA(a, flags);
}

EXPORT LPMMIOPROC WINAPI mmioInstallIOProcA(FOURCC f, LPMMIOPROC p, DWORD flags) { return NULL; }
EXPORT LPMMIOPROC WINAPI mmioInstallIOProcW(FOURCC f, LPMMIOPROC p, DWORD flags) { return NULL; }
EXPORT LRESULT WINAPI mmioSendMessage(HMMIO h, UINT m, LPARAM a, LPARAM b) { return 0; }
EXPORT MMRESULT WINAPI mmioRenameA(LPCSTR a, LPCSTR b, LPCMMIOINFO i, DWORD f)
{
    return MoveFileA(a, b) ? MMSYSERR_NOERROR : MMIOERR_FILENOTFOUND;
}

EXPORT MMRESULT WINAPI mmioDescend(HMMIO h, LPMMCKINFO ck, const MMCKINFO *parent, UINT flags)
{
    struct mmio *m = mm(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (!ck)
        return MMSYSERR_INVALPARAM;
    FOURCC want = ck->ckid, type = ck->fccType;
    if (flags & MMIO_FINDRIFF)
        want = FOURCC_RIFF;
    else if (flags & MMIO_FINDLIST)
        want = FOURCC_LIST;
    LONG end = parent ? (LONG)(parent->dwDataOffset + parent->cksize) : 0x7FFFFFFF;
    for (;;) {
        LONG p = pos_of(m);
        DWORD hd[2];
        if (p + 8 > end || mmioRead(h, (HPSTR)hd, 8) != 8)
            return MMIOERR_CHUNKNOTFOUND;
        ck->ckid = hd[0];
        ck->cksize = hd[1];
        ck->dwDataOffset = (DWORD)p + 8;
        ck->fccType = 0;
        ck->dwFlags = 0;
        if (hd[0] == FOURCC_RIFF || hd[0] == FOURCC_LIST)
            if (mmioRead(h, (HPSTR)&ck->fccType, 4) != 4)
                return MMIOERR_CHUNKNOTFOUND;
        int ok = !(flags & (MMIO_FINDCHUNK | MMIO_FINDRIFF | MMIO_FINDLIST)) ||
                 (ck->ckid == want && (!(flags & (MMIO_FINDRIFF | MMIO_FINDLIST)) || ck->fccType == type));
        if (ok) {
            if (ck->ckid != FOURCC_RIFF && ck->ckid != FOURCC_LIST)
                mmioSeek(h, (LONG)ck->dwDataOffset, SEEK_SET);
            return MMSYSERR_NOERROR;
        }
        if (mmioSeek(h, (LONG)(ck->dwDataOffset + ck->cksize + (ck->cksize & 1)), SEEK_SET) < 0)
            return MMIOERR_CHUNKNOTFOUND;
    }
}

EXPORT MMRESULT WINAPI mmioAscend(HMMIO h, LPMMCKINFO ck, UINT flags)
{
    struct mmio *m = mm(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (!ck)
        return MMSYSERR_INVALPARAM;
    if (ck->dwFlags & MMIO_DIRTY) {
        LONG p = pos_of(m);
        DWORD size = (DWORD)p - ck->dwDataOffset;
        if (size != ck->cksize) {
            ck->cksize = size;
            mmioSeek(h, (LONG)ck->dwDataOffset - 4, SEEK_SET);
            if (mmioWrite(h, (const char *)&size, 4) != 4)
                return MMIOERR_CANNOTWRITE;
        }
        if (size & 1) {
            mmioSeek(h, (LONG)(ck->dwDataOffset + size), SEEK_SET);
            if (mmioWrite(h, "", 1) != 1)
                return MMIOERR_CANNOTWRITE;
        }
        ck->dwFlags &= ~MMIO_DIRTY;
    }
    mmioSeek(h, (LONG)(ck->dwDataOffset + ck->cksize + (ck->cksize & 1)), SEEK_SET);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mmioCreateChunk(HMMIO h, LPMMCKINFO ck, UINT flags)
{
    struct mmio *m = mm(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (!ck)
        return MMSYSERR_INVALPARAM;
    if (flags & MMIO_CREATERIFF)
        ck->ckid = FOURCC_RIFF;
    else if (flags & MMIO_CREATELIST)
        ck->ckid = FOURCC_LIST;
    DWORD hd[3] = { ck->ckid, ck->cksize, ck->fccType };
    LONG n = flags & (MMIO_CREATERIFF | MMIO_CREATELIST) ? 12 : 8;
    ck->dwDataOffset = (DWORD)pos_of(m) + 8;
    if (mmioWrite(h, (const char *)hd, n) != n)
        return MMIOERR_CANNOTWRITE;
    ck->dwFlags = MMIO_DIRTY;
    return MMSYSERR_NOERROR;
}

/* ---------------------------------------------------------- PlaySound */

static int has_ch(const char *s, char c)
{
    for (; *s; s++)
        if (*s == c)
            return 1;
    return 0;
}

static struct {
    DWORD pid;                          /* 0: nothing playing */
    HWAVEOUT wo;
    WAVEHDR hdr;
    void *mem;                          /* our copy of a file, freed at the end */
} ps;

int sound_busy(void) { return ps.pid == me(); }

static void stop_sound(void)
{
    if (!ps.pid)
        return;
    waveOutReset(ps.wo);
    waveOutUnprepareHeader(ps.wo, &ps.hdr, sizeof ps.hdr);
    waveOutClose(ps.wo);
    if (ps.mem)
        HeapFree(GetProcessHeap(), 0, ps.mem);
    ps.mem = NULL;
    ps.pid = 0;
}

void sound_pump(void)
{
    if (ps.pid == me() && (ps.hdr.dwFlags & WHDR_DONE))
        stop_sound();
}

PROCESS_END void sound_process_end(DWORD pid)
{
    if (ps.pid == pid)
        ps.pid = 0;                     /* the device went with the process (wave.c) */
}

/* "fmt " and "data" of a RIFF WAVE image */
static int parse_wave(const u8 *p, u32 n, const WAVEFORMATEX **f, const u8 **data, u32 *len)
{
    if (n < 12 || memcmp(p, "RIFF", 4) || memcmp(p + 8, "WAVE", 4))
        return 0;
    u32 end = *(const u32 *)(p + 4) + 8;
    if (end > n)
        end = n;
    *f = NULL;
    *data = NULL;
    for (u32 o = 12; o + 8 <= end;) {
        u32 sz = *(const u32 *)(p + o + 4);
        if (!memcmp(p + o, "fmt ", 4) && sz >= 14)
            *f = (const WAVEFORMATEX *)(p + o + 8);
        else if (!memcmp(p + o, "data", 4)) {
            *data = p + o + 8;
            *len = sz < end - o - 8 ? sz : end - o - 8;
        }
        o += 8 + sz + (sz & 1);
    }
    return *f && *data;
}

static void *read_file(const char *name, u32 *n, int wait)
{
    file_ahead(wait, name, 0, AHEAD_WHOLE);
    HANDLE f = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) {    /* also in the Windows directory and its MEDIA folder */
        char p[MAX_PATH];
        UINT k = GetWindowsDirectoryA(p, MAX_PATH - 20);
        if (k && k < MAX_PATH - 20 && !has_ch(name, '\\') && !has_ch(name, ':')) {
            static const char *const sub[] = { "\\MEDIA\\", "\\" };
            for (int i = 0; i < 2 && f == INVALID_HANDLE_VALUE; i++) {
                snprintf_(p + k, MAX_PATH - k, "%s%s", sub[i], name);
                file_ahead(wait, p, 0, AHEAD_WHOLE);
                f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            }
        }
        if (f == INVALID_HANDLE_VALUE)
            return NULL;
    }
    DWORD size = GetFileSize(f, NULL), got = 0;
    void *m = size && size < 0x4000000 ? HeapAlloc(GetProcessHeap(), 0, size) : NULL;
    if (m && (!ReadFile(f, m, size, &got, NULL) || got != size)) {
        HeapFree(GetProcessHeap(), 0, m);
        m = NULL;
    }
    CloseHandle(f);
    *n = size;
    return m;
}

/* the sound file of an event, from the sound scheme in the registry:
 * HKCU\AppEvents\Schemes\Apps\.Default\<alias>\.Current */
static int alias_file(const char *alias, char *out, u32 n)
{
    struct reg r;
    char key[160];
    snprintf_(key, sizeof key, "AppEvents\\Schemes\\Apps\\.Default\\%s\\.Current", alias);
    return reg_find(&r) && reg_text(&r, HKEY_CURRENT_USER, key, NULL, out, n) && out[0];
}

static const char *alias_of_id(UINT_PTR id)
{
    static const struct { UINT_PTR id; const char *name; } ids[] = {
        { SND_ALIAS_SYSTEMASTERISK, "SystemAsterisk" }, { SND_ALIAS_SYSTEMQUESTION, "SystemQuestion" },
        { SND_ALIAS_SYSTEMHAND, "SystemHand" }, { SND_ALIAS_SYSTEMEXIT, "SystemExit" },
        { SND_ALIAS_SYSTEMSTART, "SystemStart" }, { SND_ALIAS_SYSTEMWELCOME, "SystemWelcome" },
        { SND_ALIAS_SYSTEMEXCLAMATION, "SystemExclamation" }, { SND_ALIAS_SYSTEMDEFAULT, ".Default" },
    };
    for (u32 i = 0; i < sizeof ids / sizeof ids[0]; i++)
        if (ids[i].id == id)
            return ids[i].name;
    return NULL;
}

static BOOL start(const u8 *img, u32 n, void *mem, DWORD flags)
{
    const WAVEFORMATEX *f;
    const u8 *data;
    u32 len = 0;
    if (!parse_wave(img, n, &f, &data, &len)) {
        if (mem)
            HeapFree(GetProcessHeap(), 0, mem);
        return FALSE;
    }
    WAVEFORMATEX fx;
    memset(&fx, 0, sizeof fx);
    memcpy(&fx, f, 16);
    /* PCM as a WAVEFORMATEX; other formats as stored (the mapper needs
     * their extra bytes) */
    if (waveOutOpen(&ps.wo, WAVE_MAPPER, f->wFormatTag == WAVE_FORMAT_PCM ? &fx : f, 0, 0, CALLBACK_NULL)) {
        if (mem)
            HeapFree(GetProcessHeap(), 0, mem);
        return FALSE;
    }
    memset(&ps.hdr, 0, sizeof ps.hdr);
    ps.hdr.lpData = (LPSTR)data;
    ps.hdr.dwBufferLength = len;
    if (flags & SND_LOOP) {
        ps.hdr.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP;
        ps.hdr.dwLoops = 0xFFFFFFFFu;
    }
    ps.mem = mem;
    ps.pid = me();
    waveOutPrepareHeader(ps.wo, &ps.hdr, sizeof ps.hdr);
    waveOutWrite(ps.wo, &ps.hdr, sizeof ps.hdr);
    if (!(flags & (SND_ASYNC | SND_LOOP))) {
        while (ps.pid == me() && !(ps.hdr.dwFlags & WHDR_DONE))
            Sleep(1);
        stop_sound();
    }
    return TRUE;
}

/* wait: the program called (DLL_WAITS), others may run while the disk reads */
static BOOL play(LPCSTR s, HMODULE mod, DWORD flags, int wait)
{
    if (wait && s && !(flags & SND_PURGE) && !card.probed) {
        code_ahead(card_ahead, 2);
        card_ahead();
    }
    if (!s || (flags & SND_PURGE)) {
        stop_sound();
        return TRUE;
    }
    if (ps.pid && (flags & SND_NOSTOP))
        return FALSE;
    stop_sound();
    if (!card_probe())
        return FALSE;
    if ((flags & SND_MEMORY) && !(flags & 0x40000))
        return start((const u8 *)s, 0x7FFFFFFF, NULL, flags);
    if ((flags & SND_RESOURCE) == SND_RESOURCE) {
        HRSRC r = FindResourceA(mod, s, "WAVE");
        HGLOBAL g = r ? LoadResource(mod, r) : NULL;
        const u8 *p = g ? LockResource(g) : NULL;
        return p ? start(p, SizeofResource(mod, r), NULL, flags) : FALSE;
    }
    char file[MAX_PATH];
    const char *name = NULL;
    if ((flags & SND_ALIAS_ID) == SND_ALIAS_ID) {
        const char *a = alias_of_id((UINT_PTR)s);
        if (a && alias_file(a, file, sizeof file))
            name = file;
    } else if (flags & SND_ALIAS) {
        if (alias_file(s, file, sizeof file))
            name = file;
    } else if (flags & SND_FILENAME) {
        name = s;
    } else {                            /* an alias, or else a file name */
        name = alias_file(s, file, sizeof file) ? file : s;
    }
    u32 n = 0;
    void *m = name ? read_file(name, &n, wait) : NULL;
    if (!m && !(flags & SND_NODEFAULT) && alias_file(".Default", file, sizeof file))
        m = read_file(file, &n, wait);
    if (wait)
        stop_sound();                   /* one started while the disk read */
    return m ? start(m, n, m, flags) : FALSE;
}

EXPORT BOOL WINAPI PlaySoundA(LPCSTR s, HMODULE mod, DWORD flags) { return play(s, mod, flags, DLL_WAITS()); }

static BOOL play_w(LPCWSTR s, HMODULE mod, DWORD flags, int wait)
{
    if (!s || (flags & SND_MEMORY) || (flags & SND_ALIAS_ID) == SND_ALIAS_ID || !((UINT_PTR)s >> 16))
        return play((LPCSTR)s, mod, flags, wait);
    char a[MAX_PATH];
    ansi_from(a, s, sizeof a);
    return play(a, mod, flags, wait);
}

EXPORT BOOL WINAPI PlaySoundW(LPCWSTR s, HMODULE mod, DWORD flags) { return play_w(s, mod, flags, DLL_WAITS()); }

EXPORT BOOL WINAPI sndPlaySoundA(LPCSTR s, UINT flags) { return play(s, NULL, flags & 0xFF, DLL_WAITS()); }
EXPORT BOOL WINAPI sndPlaySoundW(LPCWSTR s, UINT flags) { return play_w(s, NULL, flags & 0xFF, DLL_WAITS()); }
