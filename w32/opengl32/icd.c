/* OPENGL32.DLL: finding and loading the display driver's OpenGL driver
 * (docs/cleanroom/opengl.md "Finding the driver"), and ours that draws in
 * software.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "opengl32.h"
#include "../lib/advreg.h"

#define OPENGL_GETINFO 4353             /* also the DDK's name for the question */
#define DRIVERS "Software\\Microsoft\\Windows\\CurrentVersion\\OpenGLdrivers"

struct getinfo {
    DWORD version;                      /* of this structure: 2 */
    DWORD driver_version;               /* for DrvValidateVersion */
    char name[260];                     /* the value in DRIVERS, not wide on Windows 98 */
};

static int ask_display(HDC dc, struct getinfo *g)
{
    DWORD what = OPENGL_GETINFO, zero = 0;
    memset(g, 0, sizeof *g);
    if (ExtEscape(dc, QUERYESCSUPPORT, sizeof what, (LPCSTR)&what, 0, NULL) <= 0 ||
        ExtEscape(dc, OPENGL_GETINFO, sizeof zero, (LPCSTR)&zero, sizeof *g, (LPSTR)g) <= 0)
        return 0;
    g->name[sizeof g->name - 1] = 0;
    return g->name[0] != 0;
}

static void functions(HMODULE m, struct icd *d)
{
    static const char *const names[] = {
        "ValidateVersion", "DescribePixelFormat", "SetPixelFormat", "SwapBuffers", "SwapLayerBuffers", "CreateContext",
        "CreateLayerContext", "DeleteContext", "SetContext", "ReleaseContext", "CopyContext", "ShareLists", "GetProcAddress",
        "DescribeLayerPlane", "SetLayerPaletteEntries", "GetLayerPaletteEntries", "RealizeLayerPalette", "CreateContextFormat",
    };
    _Static_assert(sizeof *d == sizeof names, "a name for every function");
    char name[40];
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++) {
        snprintf_(name, sizeof name, "Drv%s", names[i]);
        ((FARPROC *)d)[i] = GetProcAddress(m, name);
    }
}

static HMODULE load(const struct getinfo *g, struct icd *d)
{
    char dll[MAX_PATH];
    struct reg r;
    if (!reg_find(&r) || !reg_text(&r, HKEY_LOCAL_MACHINE, DRIVERS, g->name, dll, sizeof dll)) {
        dbgout("opengl: no driver for \"%s\" in the registry\n", g->name);
        return NULL;
    }
    HMODULE m = LoadLibraryA(dll);
    if (!m) {
        dbgout("opengl: \"%s\" does not load, error %u\n", dll, (u32)GetLastError());
        return NULL;
    }
    functions(m, d);
    if (!d->DescribePixelFormat || !d->SetPixelFormat || !d->SwapBuffers || !(d->CreateContext || d->CreateLayerContext) || !d->DeleteContext ||
        !d->SetContext || !d->ReleaseContext || (d->ValidateVersion && !d->ValidateVersion(g->driver_version))) {
        dbgout("opengl: \"%s\" is no driver for version %u\n", dll, (u32)g->driver_version);
        FreeLibrary(m);
        return NULL;
    }
    dbgout("opengl: \"%s\" is \"%s\"\n", g->name, dll);
    return m;
}

const struct icd *icd_get(HDC dc)
{
    static struct icd driver;
    static HMODULE loaded;
    if (loaded)
        return &driver;
    struct getinfo g;
    if (!ask_display(dc, &g))
        return NULL;
    EnterCriticalSection(&gl_lock);
    if (!loaded)
        loaded = load(&g, &driver);
    LeaveCriticalSection(&gl_lock);
    return loaded ? &driver : NULL;
}

const struct icd *icd_software(void)
{
    static struct icd driver;
    static HMODULE loaded;
    if (loaded)
        return &driver;
    EnterCriticalSection(&gl_lock);
    if (!loaded) {
        HMODULE m = LoadLibraryA("W98GL.DLL");
        if (m)
            functions(m, &driver);
        else
            dbgout("opengl: W98GL.DLL does not load, error %u\n", (u32)GetLastError());
        loaded = m;
    }
    LeaveCriticalSection(&gl_lock);
    return loaded ? &driver : NULL;
}

const struct icd *icd_of_format(HDC dc, int *f)
{
    const struct icd *icd = icd_get(dc);
    int n = icd ? imax(icd->DescribePixelFormat(dc, 1, 0, NULL), 0) : 0;
    if (*f <= n)
        return icd;
    *f -= n;
    return icd_software();
}
