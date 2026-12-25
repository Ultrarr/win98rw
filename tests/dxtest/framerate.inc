/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c: the frame counter, win98rw's own (W98RW_FPS=3) or the
 * stand-in DDRAW.DLL next to the program, which only writes the report. */

#define FPS_FILE "C:\\FPS.TXT"
#define GROUND 0x55                     /* no colour of the digits, at any depth */

static const char *find(const char *t, const char *what)
{
    int n = lstrlenA(what);
    for (; *t; t++) {
        int i = 0;
        while (i < n && t[i] == what[i])
            i++;
        if (i == n)
            return t;
    }
    return NULL;
}

/* the pixels in w x h at the top left corner that are not c */
static int corner(IDirectDrawSurface *s, int w, int h, int bytes, DWORD c)
{
    LONG pitch;
    BYTE *p = lock(s, &pitch);
    int n = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            DWORD v = 0;
            for (int i = 0; i < bytes; i++)
                v |= (DWORD)p[y * pitch + x * bytes + i] << 8 * i;
            n += v != c;
        }
    IDirectDrawSurface_Unlock(s, NULL);
    return n;
}

/* Shows frames for ms: page flips, or copies of the whole screen with a
 * small one over each of them. */
static int show_frames(IDirectDrawSurface *f, IDirectDrawSurface *b, DWORD ms, DWORD c)
{
    DWORD t0 = now();
    int n = 0;
    RECT spot = { 300, 150, 316, 166 };
    while (now() - t0 < ms) {
        DWORD start = now();
        fill(b, NULL, c);
        DDSCAPS caps;
        HR(IDirectDrawSurface_GetCaps(b, &caps), DD_OK);
        if (caps.dwCaps & DDSCAPS_BACKBUFFER)
            HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        else {
            HR(IDirectDrawSurface_Blt(f, NULL, b, NULL, DDBLT_WAIT, NULL), DD_OK);
            HR(IDirectDrawSurface_BltFast(f, 200, 100, b, &spot, DDBLTFAST_WAIT), DD_OK);
        }
        n++;
        while (now() - start < 40)
            Sleep(1);
    }
    return n;
}

/* the last report's numbers: its average rate in tenths and the frames */
static void read_report(const char *how, const char *mode, int frames, DWORD ms)
{
    static char t[8192];
    DWORD n = 0;
    HANDLE h = CreateFileA(FPS_FILE, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(h != INVALID_HANDLE_VALUE, "no " FPS_FILE);
    ReadFile(h, t, sizeof t - 1, &n, NULL);
    CloseHandle(h);
    DeleteFileA(FPS_FILE);
    t[n] = 0;
    const char *a = find(t, "average ");
    CHECK(find(t, "DXTEST.EXE ") && find(t, mode) && find(t, how) && a, "the report: %s", t);
    int rate = 0, want = (int)(frames * 10000 / ms);
    for (a += 8; *a && *a != ','; a++)
        if (*a != '.')
            rate = rate * 10 + *a - '0';
    CHECK(rate > want * 9 / 10 && rate < want * 11 / 10, "average %d tenths, %d frames in %u ms", rate, frames, (unsigned)ms);
    note("%s %s, %d frames shown, reported %d.%d a second", mode, how, frames, rate / 10, rate % 10);
}

static void t_framerate(void)
{
    static const struct { int w, h, bpp; } modes[] = { { 640, 480, 8 }, { 640, 480, 16 }, { 320, 200, 8 } };
    const DWORD ms = 2500;
    DeleteFileA(FPS_FILE);
    for (int m = 0; m < 3; m++) {
        int w = modes[m].w, h = modes[m].h, bytes = modes[m].bpp / 8, k = w >= 512 ? 2 : 1;
        char mode[32];
        wsprintfA(mode, "%dx%dx%d", w, h, modes[m].bpp);
        for (int flips = 1; flips >= 0; flips--) {
            IDirectDraw *dd = NULL;
            HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
            HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DD_OK);
            HR(IDirectDraw_SetDisplayMode(dd, (DWORD)w, (DWORD)h, (DWORD)modes[m].bpp), DD_OK);
            IDirectDrawSurface *f = mk_primary(dd, flips), *b = NULL;
            DDSCAPS caps = { DDSCAPS_BACKBUFFER };
            if (flips)
                HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
            else
                b = mk_surface(dd, w, h, 0, DDSCAPS_SYSTEMMEMORY);
            DWORD t0 = now();
            int n = show_frames(f, b, ms, GROUND);
            t0 = now() - t0;
            /* the digits are in their box, and nowhere else */
            int in = corner(f, 32 * k, 9 * k, bytes, GROUND), all = corner(f, w, h, bytes, GROUND);
            int box = GetEnvironmentVariableA("W98RW_FPS", NULL, 0) ? 32 * 9 * k * k : 0;
            CHECK(in == box && all == in, "%s: %d pixels of the digits' box, %d on the screen", mode, in, all);
            int dark = corner(f, 32 * k, 9 * k, bytes, 0);
            CHECK(!box || (dark >= 20 * k * k && dark < in / 2), "%s: %d pixels of the digits", mode, dark);
            IDirectDrawSurface_Release(b);
            IDirectDrawSurface_Release(f);
            HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
            IDirectDraw_Release(dd);
            read_report(flips ? "by page flips" : "by drawing", mode, n, t0);
        }
    }
}
