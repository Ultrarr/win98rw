/* ddcost: what the DirectDraw calls that games make cost.
 *
 * The rows are the calls, flags, sizes and kinds of memory that the logs of
 * 13 games hold most of (docs/directx/ddraw-games.md). Each is repeated until
 * 10 ms have passed on QueryPerformanceCounter, three times; the fastest
 * round is printed, in nanoseconds a call, to the debug console (port E9h)
 * and to DDCOST.TXT next to the program.
 *
 *   DDCOST [WxHxBPP...] [=TEXT]     without modes: 640x480x8 640x480x16
 *                                   320x200x8; only the rows with TEXT in them
 *
 * Runs on Windows 98 and win98rw alike. No C runtime: mingw's has CMOV in
 * it, which a Pentium MMX lacks. Build: see README.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <ddraw.h>

#define ROUND_MS 10
#define ROUNDS 3

static LARGE_INTEGER freq;
static HANDLE out;
static HWND win;
static IDirectDraw *dd;
static IDirectDraw2 *dd2;
static IDirectDrawSurface *pri, *back, *sys, *sys2, *keyed, *vid, *vkeyed, *strip;
static IDirectDrawPalette *pal;
static PALETTEENTRY colours[256];
static int width, height, bits;
static const char *only = "";          /* the rows asked for */
static HRESULT hr;

/* what tools/qprof counts between */
#define PHASE(n) __asm__ volatile("mov %0, %%eax" :: "i"(0x4D525000 | (n)) : "eax")
static void zero(void *p, DWORD n) { for (BYTE *b = p; n--; ) *b++ = 0; }

static void put(const char *s)
{
    DWORD done, n = (DWORD)lstrlenA(s);
    for (const char *c = s; *c; c++)
        __asm__ volatile("outb %0, $0xE9" :: "a"(*c));
    WriteFile(out, s, n, &done, NULL);
}

/* ------------------------------------------------------------ the calls */

static void none(void) { }
static void is_lost(void) { hr = IDirectDrawSurface_IsLost(pri); }
static void addref(void) { IDirectDrawSurface_AddRef(sys); IDirectDrawSurface_Release(sys); }
static void dd_addref(void) { IDirectDraw_AddRef(dd); IDirectDraw_Release(dd); }
static void get_caps(void) { DDSCAPS c; hr = IDirectDrawSurface_GetCaps(back, &c); }
static void get_desc(void)
{
    DDSURFACEDESC d;
    d.dwSize = sizeof d;
    hr = IDirectDrawSurface_GetSurfaceDesc(back, &d);
}
static void get_format(void) { DDPIXELFORMAT f; f.dwSize = sizeof f; hr = IDirectDrawSurface_GetPixelFormat(back, &f); }
static void get_attached(void)
{
    DDSCAPS c = { DDSCAPS_BACKBUFFER };
    IDirectDrawSurface *s;
    hr = IDirectDrawSurface_GetAttachedSurface(pri, &c, &s);
    if (!hr) IDirectDrawSurface_Release(s);
}
static void query(void)
{
    IDirectDrawSurface2 *s;
    hr = IDirectDrawSurface_QueryInterface(sys, &IID_IDirectDrawSurface2, (void **)&s);
    if (!hr) IDirectDrawSurface2_Release(s);
}
static void blank_status(void) { BOOL b; hr = IDirectDraw_GetVerticalBlankStatus(dd, &b); }
static void scan_line(void) { DWORD l; hr = IDirectDraw_GetScanLine(dd, &l); }
static void wait_blank(void) { hr = IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL); }
static void display_mode(void) { DDSURFACEDESC d; d.dwSize = sizeof d; hr = IDirectDraw_GetDisplayMode(dd, &d); }
static void dd_caps(void) { static DDCAPS c; c.dwSize = sizeof c; hr = IDirectDraw_GetCaps(dd, &c, NULL); }
static void free_memory(void)
{
    DDSCAPS c = { DDSCAPS_VIDEOMEMORY };
    DWORD t, f;
    hr = IDirectDraw2_GetAvailableVidMem(dd2, &c, &t, &f);
}

static void lock(IDirectDrawSurface *s, RECT *r, DWORD flags)
{
    DDSURFACEDESC d;
    d.dwSize = sizeof d;
    hr = IDirectDrawSurface_Lock(s, r, &d, flags, NULL);
    if (!hr) hr = IDirectDrawSurface_Unlock(s, NULL);
}
static RECT part = { 64, 32, 192, 132 };
static void lock_pri(void) { lock(pri, NULL, DDLOCK_WAIT); }
static void lock_back(void) { lock(back, NULL, DDLOCK_WAIT); }
static void lock_sys(void) { lock(sys, NULL, DDLOCK_WAIT); }
static void lock_sys_open(void) { lock(sys, NULL, DDLOCK_WAIT | DDLOCK_NOSYSLOCK); }
static void lock_pri_part(void) { lock(pri, &part, DDLOCK_WAIT); }

static int bw, bh;                      /* the size of the row's copies */
static void fast(IDirectDrawSurface *d, IDirectDrawSurface *s, DWORD key)
{
    RECT r = { 0, 0, bw, bh };
    hr = IDirectDrawSurface_BltFast(d, 16 * (bw < width), 0, s, &r, key | DDBLTFAST_WAIT);
}
static void sys_pri(void) { fast(pri, sys, 0); }
static void sys_back(void) { fast(back, sys, 0); }
static void sys_sys(void) { fast(sys2, sys, 0); }
static void key_sys(void) { fast(sys2, keyed, DDBLTFAST_SRCCOLORKEY); }
static void key_back(void) { fast(back, keyed, DDBLTFAST_SRCCOLORKEY); }
static void vid_back(void) { fast(back, vid, 0); }
static void vid_sys(void) { fast(sys2, vid, 0); }
static void vkey_back(void) { fast(back, vkeyed, DDBLTFAST_SRCCOLORKEY); }

static void blt(IDirectDrawSurface *d, IDirectDrawSurface *s, DWORD flags)
{
    RECT r = { 0, 0, bw, bh };
    hr = IDirectDrawSurface_Blt(d, &r, s, &r, flags | DDBLT_WAIT, NULL);
}
static void blt_back(void) { blt(back, sys, 0); }
static void blt_key_back(void) { blt(back, keyed, DDBLT_KEYSRC); }
static void blt_twice(void)
{
    RECT to = { 0, 0, bw, bh }, from = { 0, 0, bw / 2, bh / 2 };
    hr = IDirectDrawSurface_Blt(back, &to, sys, &from, DDBLT_WAIT, NULL);
}
static void blt_stretch(void)
{
    RECT to = { 0, 0, bw, bh }, from = { 0, 0, bw * 3 / 4, bh * 3 / 4 };
    hr = IDirectDrawSurface_Blt(back, &to, sys, &from, DDBLT_WAIT, NULL);
}
static void colour(IDirectDrawSurface *d)
{
    RECT r = { 0, 0, bw, bh };
    DDBLTFX fx;
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 0x1234;
    hr = IDirectDrawSurface_Blt(d, &r, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
}
static void fill_back(void) { colour(back); }
static void fill_sys(void) { colour(sys); }

static void flip(void) { hr = IDirectDrawSurface_Flip(pri, NULL, DDFLIP_WAIT); }
static void flip_try(void) { hr = IDirectDrawSurface_Flip(pri, NULL, 0); }

static void entries(DWORD first, DWORD n) { colours[first].peRed ^= 0x40; hr = IDirectDrawPalette_SetEntries(pal, 0, first, n, colours + first); }
static void pal_all(void) { entries(0, 256); }
static void pal_some(void) { entries(224, 16); }
static void pal_one(void) { entries(100, 1); }
static void pal_get(void) { hr = IDirectDrawPalette_GetEntries(pal, 0, 0, 256, colours); }
static void pal_set(void) { hr = IDirectDrawSurface_SetPalette(pri, pal); }

static void colour_key(void) { DDCOLORKEY k = { 0, 0 }; hr = IDirectDrawSurface_SetColorKey(keyed, DDCKEY_SRCBLT, &k); }
static void get_dc(IDirectDrawSurface *s) { HDC dc; hr = IDirectDrawSurface_GetDC(s, &dc); if (!hr) hr = IDirectDrawSurface_ReleaseDC(s, dc); }
static void dc_sys(void) { get_dc(sys); }
static void dc_back(void) { get_dc(back); }

static void blt_status(void) { hr = IDirectDrawSurface_GetBltStatus(back, DDGBS_ISBLTDONE); }
static void lock_vid(void) { lock(strip, NULL, DDLOCK_WAIT); }

/* a frame of a match in Worms Armageddon, put together from its log: the
 * sky from a strip that it fills again for every 32 rows, then the land in
 * tiles; the game shows no pointer */
static int hidden;
static void still(void)
{
    hr = IDirectDrawSurface_GetBltStatus(back, DDGBS_ISBLTDONE);
    hr = IDirectDrawSurface_GetBltStatus(pri, DDGBS_ISBLTDONE);
}
static void worms(void)
{
    RECT sky = { 0, 0, 64, 32 }, land = { 0, 0, 64, 58 };
    DWORD i, n;
    if (!hidden)
        hidden = 1, ShowCursor(FALSE);
    IDirectDrawSurface_IsLost(pri);
    IDirectDrawSurface_IsLost(back);
    for (n = 0; n < 15; n++) {
        still();
        lock_vid();
        for (i = 0; i < 10; i++)
            hr = IDirectDrawSurface_BltFast(back, i * 64, n * 32, strip, &sky, DDBLTFAST_WAIT);
    }
    for (n = 0; n < 2; n++) {
        still();
        get_desc();
        still();
        lock_back();
        IDirectDrawSurface_IsLost(pri);
    }
    for (n = 0; n < 90; n++)
        hr = IDirectDrawSurface_BltFast(back, n % 10 * 64, n / 10 * 48, vkeyed, &land,
                                        DDBLTFAST_WAIT | DDBLTFAST_SRCCOLORKEY);
    flip();
}

static IDirectDrawSurface *surface(int w, int h, DWORD caps)
{
    DDSURFACEDESC d;
    IDirectDrawSurface *s = NULL;
    zero(&d, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | caps;
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    hr = IDirectDraw_CreateSurface(dd, &d, &s, NULL);
    return s;
}
static void make(int w, int h, DWORD caps) { IDirectDrawSurface *s = surface(w, h, caps); if (s) IDirectDrawSurface_Release(s); }
static void make_sys(void) { make(24, 24, DDSCAPS_SYSTEMMEMORY); }
static void make_big(void) { make(width, height, DDSCAPS_SYSTEMMEMORY); }
static void make_vid(void) { make(24, 24, DDSCAPS_VIDEOMEMORY); }

/* ------------------------------------------------------------- the rows */

enum { ALWAYS, VIDEO = 1, PALETTE = 2 };
static const struct row {
    const char *name;
    void (*call)(void);
    int w, h;                           /* 0: the screen */
    int needs;
} rows[] = {
    { "IsLost", is_lost },
    { "surface AddRef+Release", addref },
    { "object AddRef+Release", dd_addref },
    { "GetCaps", get_caps },
    { "GetSurfaceDesc", get_desc },
    { "GetPixelFormat", get_format },
    { "GetBltStatus", blt_status },
    { "GetAttachedSurface+Release", get_attached },
    { "QueryInterface+Release", query },
    { "GetVerticalBlankStatus", blank_status },
    { "GetScanLine", scan_line },
    { "WaitForVerticalBlank", wait_blank },
    { "GetDisplayMode", display_mode },
    { "object GetCaps", dd_caps },
    { "GetAvailableVidMem", free_memory },
    { "Lock+Unlock primary", lock_pri },
    { "Lock+Unlock primary, a part", lock_pri_part },
    { "Lock+Unlock back", lock_back },
    { "Lock+Unlock video 640x32", lock_vid, 0, 0, VIDEO },
    { "Lock+Unlock system", lock_sys },
    { "Lock+Unlock system NOSYSLOCK", lock_sys_open },
    { "BltFast system>primary screen", sys_pri },
    { "BltFast system>primary 64x64", sys_pri, 64, 64 },
    { "BltFast system>primary 32x32", sys_pri, 32, 32 },
    { "BltFast system>primary 8x8", sys_pri, 8, 8 },
    { "BltFast system>back screen", sys_back },
    { "BltFast system>back 640x176", sys_back, 640, 176 },
    { "BltFast system>system screen", sys_sys },
    { "BltFast system>system 128x128", sys_sys, 128, 128 },
    { "BltFast system>system 64x64", sys_sys, 64, 64 },
    { "BltFast system>system 64x32", sys_sys, 64, 32 },
    { "BltFast system>system 24x24", sys_sys, 24, 24 },
    { "BltFast system>system 8x8", sys_sys, 8, 8 },
    { "BltFast system>system 2x64", sys_sys, 2, 64 },
    { "BltFast keyed system>system 256x128", key_sys, 256, 128 },
    { "BltFast keyed system>system 64x64", key_sys, 64, 64 },
    { "BltFast keyed system>system 32x32", key_sys, 32, 32 },
    { "BltFast keyed system>system 13x17", key_sys, 13, 17 },
    { "BltFast keyed system>system 6x10", key_sys, 6, 10 },
    { "BltFast keyed system>back 64x64", key_back, 64, 64 },
    { "BltFast keyed system>back 32x32", key_back, 32, 32 },
    { "BltFast keyed system>back 13x17", key_back, 13, 17 },
    { "BltFast video>back 64x32", vid_back, 64, 32, VIDEO },
    { "BltFast video>system 64x32", vid_sys, 64, 32, VIDEO },
    { "BltFast keyed video>back 64x32", vkey_back, 64, 32, VIDEO },
    { "Blt system>back screen", blt_back },
    { "Blt system>back 32x32", blt_back, 32, 32 },
    { "Blt keyed system>back 32x32", blt_key_back, 32, 32 },
    { "Blt system>back twice the size, screen", blt_twice },
    { "Blt system>back 4/3 the size, screen", blt_stretch },
    { "Blt COLORFILL back screen", fill_back },
    { "Blt COLORFILL back 32x32", fill_back, 32, 32 },
    { "Blt COLORFILL system screen", fill_sys },
    { "Blt COLORFILL system 10x11", fill_sys, 10, 11 },
    { "Flip WAIT", flip },
    { "Flip without WAIT", flip_try },
    { "SetEntries 256", pal_all, 0, 0, PALETTE },
    { "SetEntries 16", pal_some, 0, 0, PALETTE },
    { "SetEntries 1", pal_one, 0, 0, PALETTE },
    { "GetEntries 256", pal_get, 0, 0, PALETTE },
    { "SetPalette", pal_set, 0, 0, PALETTE },
    { "SetColorKey", colour_key },
    { "GetDC+ReleaseDC system", dc_sys },
    { "GetDC+ReleaseDC back", dc_back },
    { "CreateSurface+Release system 24x24", make_sys },
    { "CreateSurface+Release system screen", make_big },
    { "CreateSurface+Release video 24x24", make_vid, 0, 0, VIDEO },
    { "a frame of Worms, 640x480", worms, 640, 480, VIDEO },    /* the last: it hides the pointer */
};

static int has(const char *s, const char *part)
{
    for (; *s; s++) {
        int i = 0;
        while (part[i] && s[i] == part[i])
            i++;
        if (!part[i])
            return 1;
    }
    return 0;
}

static LONGLONG now(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

/* picoseconds a call, the fastest of ROUNDS */
static LONGLONG measure(void (*call)(void))
{
    LONGLONG limit = freq.QuadPart * ROUND_MS / 1000, best = 0;
    DWORD n = 1;
    for (int round = 0; round < ROUNDS; ) {
        LONGLONG t = now();
        PHASE(1);
        for (DWORD i = 0; i < n; i++)
            call();
        PHASE(0);
        t = now() - t;
        if (t < limit && n < 1u << 24) {
            n = t < limit / 8 ? n * 8 : n * 2;
            continue;
        }
        t = t * 1000000 / freq.QuadPart * 1000000 / n;
        if (!round || t < best)
            best = t;
        round++;
    }
    return best;
}

/* every fourth 8-pixel run transparent, and the outline of a sprite */
static void paint(IDirectDrawSurface *s, int key)
{
    DDSURFACEDESC d;
    d.dwSize = sizeof d;
    if (!s || IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT, NULL))
        return;
    int step = bits / 8;
    for (int y = 0; y < (int)d.dwHeight; y++)
        for (int x = 0; x < (int)d.dwWidth; x++) {
            BYTE *p = (BYTE *)d.lpSurface + y * d.lPitch + x * step;
            int clear = key && ((x >> 3 & 3) == (y >> 3 & 3) || (x + y) % 23 == 0);
            for (int b = 0; b < step; b++)
                p[b] = clear ? 0 : (BYTE)(x + y * 3 + b) | 1;
        }
    IDirectDrawSurface_Unlock(s, NULL);
}

static const char *kind(IDirectDrawSurface *s)
{
    DDSCAPS c = { 0 };
    if (s)
        IDirectDrawSurface_GetCaps(s, &c);
    return !s ? "none" : c.dwCaps & DDSCAPS_VIDEOMEMORY ? "video" : "system";
}

static void drop(IDirectDrawSurface **s) { if (*s) IDirectDrawSurface_Release(*s); *s = NULL; }

static void mode(void)
{
    char line[160];
    DDSURFACEDESC d;
    DDSCAPS c = { DDSCAPS_BACKBUFFER };
    DDCOLORKEY key = { 0, 0 };
    if ((hr = IDirectDraw_SetDisplayMode(dd, (DWORD)width, (DWORD)height, (DWORD)bits))) {
        wsprintfA(line, "DDCOST: mode %dx%dx%d: %08lx\r\n", width, height, bits, hr);
        put(line);
        return;
    }
    zero(&d, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    d.dwBackBufferCount = 1;
    if ((hr = IDirectDraw_CreateSurface(dd, &d, &pri, NULL)) ||
        (hr = IDirectDrawSurface_GetAttachedSurface(pri, &c, &back))) {
        wsprintfA(line, "DDCOST: chain %08lx\r\n", hr);
        put(line);
        return;
    }
    sys = surface(width, height, DDSCAPS_SYSTEMMEMORY);
    sys2 = surface(width, height, DDSCAPS_SYSTEMMEMORY);
    keyed = surface(width, height, DDSCAPS_SYSTEMMEMORY);
    vid = surface(64, 64, DDSCAPS_VIDEOMEMORY);
    vkeyed = surface(64, 64, DDSCAPS_VIDEOMEMORY);
    strip = surface(640, 32, DDSCAPS_VIDEOMEMORY);
    paint(sys, 0);
    paint(keyed, 1);
    paint(vid, 0);
    paint(vkeyed, 1);
    IDirectDrawSurface_SetColorKey(keyed, DDCKEY_SRCBLT, &key);
    if (vkeyed)
        IDirectDrawSurface_SetColorKey(vkeyed, DDCKEY_SRCBLT, &key);
    pal = NULL;
    if (bits == 8) {
        for (int i = 0; i < 256; i++)
            colours[i] = (PALETTEENTRY){ (BYTE)i, (BYTE)(255 - i), (BYTE)(i * 3), 0 };
        IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, colours, &pal, NULL);
        IDirectDrawSurface_SetPalette(pri, pal);
    }
    wsprintfA(line, "DDCOST: mode %dx%dx%d back %s offscreen %s\r\n", width, height, bits, kind(back), kind(vid));
    put(line);
    LONGLONG empty = measure(none);
    for (const struct row *r = rows; r < rows + sizeof rows / sizeof *rows; r++) {
        if (!has(r->name, only) || ((r->needs & VIDEO) && (!vid || !vkeyed || !strip)) || ((r->needs & PALETTE) && !pal))
            continue;
        bw = r->w ? r->w : width;
        bh = r->h ? r->h : height;
        if (bw > width || bh > height)
            continue;
        hr = DD_OK;
        LONGLONG ns = (measure(r->call) - empty + 500) / 1000;
        wsprintfA(line, "%s | %lu ns", r->name, (unsigned long)ns);
        put(line);
        if (hr)
            wsprintfA(line, " (%08lx)\r\n", hr);
        put(hr ? line : "\r\n");
    }
    if (hidden)
        hidden = 0, ShowCursor(TRUE);
    drop(&strip); drop(&vkeyed); drop(&vid); drop(&keyed); drop(&sys2); drop(&sys); drop(&back); drop(&pri);
    if (pal)
        IDirectDrawPalette_Release(pal);
}

static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

static int number(const char **p)
{
    int n = 0;
    while (**p >= '0' && **p <= '9')
        n = n * 10 + *(*p)++ - '0';
    if (**p == 'x')
        (*p)++;
    return n;
}

void WINAPI start(void)
{
    char path[MAX_PATH];
    HINSTANCE hi = GetModuleHandleA(NULL);
    int k = GetModuleFileNameA(NULL, path, sizeof path - 12);
    while (k && path[k - 1] != '\\')
        k--;
    lstrcpyA(path + k, "DDCOST.TXT");
    out = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    const char *arg = GetCommandLineA();
    if (*arg == '"')
        for (arg++; *arg && *arg != '"'; arg++) ;
    while (*arg && *arg != ' ')
        arg++;
    for (const char *c = arg; *c; c++)
        if (*c == '=')
            only = c + 1;
    WNDCLASSA wc = { 0, wp, 0, 0, hi, 0, 0, 0, 0, "ddcost" };
    RegisterClassA(&wc);
    win = CreateWindowExA(WS_EX_TOPMOST, "ddcost", "ddcost", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, hi, 0);
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
    QueryPerformanceFrequency(&freq);
    if ((hr = DirectDrawCreate(NULL, &dd, NULL)) ||
        (hr = IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2)) ||
        (hr = IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE | DDSCL_ALLOWMODEX))) {
        put("DDCOST: no DirectDraw\r\n");
    } else {
        int any = 0;
        while (*arg) {
            while (*arg == ' ')
                arg++;
            if (*arg < '0' || *arg > '9')
                break;
            width = number(&arg);
            height = number(&arg);
            bits = number(&arg);
            mode();
            any = 1;
        }
        static const int usual[3][3] = { { 640, 480, 8 }, { 640, 480, 16 }, { 320, 200, 8 } };
        for (int i = 0; i < 3 && !any; i++) {
            width = usual[i][0];
            height = usual[i][1];
            bits = usual[i][2];
            mode();
        }
        IDirectDraw_RestoreDisplayMode(dd);
        IDirectDraw2_Release(dd2);
        IDirectDraw_Release(dd);
    }
    put("DDCOST done\r\n");
    CloseHandle(out);
    ExitProcess(0);
}
