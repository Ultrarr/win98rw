/* Installable drivers as the Win32 SDK describes them: OpenDriver loads
 * the DLL named in a SYSTEM.INI section ("drivers32" unless the caller
 * names another; a name that is not there is taken as the file name) and
 * talks to its exported DriverProc: DRV_LOAD and DRV_ENABLE when the DLL
 * is first opened in the process, DRV_OPEN for each instance (its answer
 * is the instance's id), DRV_CLOSE, and DRV_DISABLE and DRV_FREE when the
 * last instance goes. Also the helpers MCI drivers call.
 * Our choice: a process has at most MAX_DRV drivers open at a time.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "mci.h"

#define MAX_DRV 16
#define DRV_BASE 0x4D00                 /* HDRVR = DRV_BASE + slot */

/* WINMM's data is shared: each driver carries the process that opened it */
static struct idrv {
    DWORD pid;
    HMODULE mod;
    DRIVERPROC proc;
    DWORD_PTR id;
    u8 used;
} drv[MAX_DRV];

static struct idrv *of(HDRVR h)
{
    u32 i = (u32)(DWORD_PTR)h - DRV_BASE;
    return i < MAX_DRV && drv[i].used && drv[i].pid == me() ? &drv[i] : NULL;
}

static int users(HMODULE m)
{
    int n = 0;
    for (int i = 0; i < MAX_DRV; i++)
        n += drv[i].used && drv[i].pid == me() && drv[i].mod == m;
    return n;
}

/* the DLL of a driver name: SYSTEM.INI [section] name=file params */
static void dll_of(const char *name, const char *section, char *dll, u32 n, char *params, u32 pn)
{
    dll[0] = params[0] = 0;
    if (section && GetPrivateProfileStringA(section, name, "", dll, n, "system.ini")) {
        char *p = dll;
        while (*p && *p != ' ' && *p != '\t')
            p++;
        if (*p) {
            *p++ = 0;
            while (*p == ' ' || *p == '\t')
                p++;
            strncpy_(params, p, pn);
        }
    }
    if (!dll[0])
        strncpy_(dll, name, n);
}

HDRVR driver_open(const char *name, const char *section, LPARAM lp)
{
    char dll[MAX_PATH], params[128];
    WCHAR wparams[128];
    if (!name || !name[0])
        return NULL;
    dll_of(name, section ? section : "drivers32", dll, sizeof dll, params, sizeof params);
    int slot = -1;
    for (int i = 0; i < MAX_DRV && slot < 0; i++)
        if (!drv[i].used)
            slot = i;
    if (slot < 0)
        return NULL;
    HMODULE m = LoadLibraryA(dll);
    if (!m)
        return NULL;
    DRIVERPROC proc = (DRIVERPROC)GetProcAddress(m, "DriverProc");
    if (!proc) {
        FreeLibrary(m);
        return NULL;
    }
    struct idrv *d = &drv[slot];
    HDRVR h = (HDRVR)(DWORD_PTR)(DRV_BASE + slot);
    if (!users(m)) {                    /* the first instance in this process */
        if (!proc(0, h, DRV_LOAD, 0, 0)) {
            FreeLibrary(m);
            return NULL;
        }
        proc(0, h, DRV_ENABLE, 0, 0);
    }
    d->pid = me();
    d->mod = m;
    d->proc = proc;
    d->id = 0;
    d->used = 1;
    wide_from(wparams, params, 128);
    d->id = (DWORD_PTR)proc(0, h, DRV_OPEN, (LPARAM)wparams, lp);
    if (!d->id) {
        d->used = 0;
        if (!users(m)) {
            proc(0, h, DRV_DISABLE, 0, 0);
            proc(0, h, DRV_FREE, 0, 0);
        }
        FreeLibrary(m);
        return NULL;
    }
    return h;
}

EXPORT HDRVR WINAPI OpenDriverA(LPCSTR name, LPCSTR section, LPARAM lp) { return driver_open(name, section, lp); }

EXPORT HDRVR WINAPI OpenDriver(LPCWSTR name, LPCWSTR section, LPARAM lp)
{
    char n[MAX_PATH], s[64];
    if (!name)
        return NULL;
    ansi_from(n, name, sizeof n);
    if (section)
        ansi_from(s, section, sizeof s);
    return driver_open(n, section ? s : NULL, lp);
}

EXPORT LRESULT WINAPI SendDriverMessage(HDRVR h, UINT m, LPARAM a, LPARAM b)
{
    struct idrv *d = of(h);
    return d ? d->proc(d->id, h, m, a, b) : 0;
}

EXPORT LRESULT WINAPI CloseDriver(HDRVR h, LPARAM a, LPARAM b)
{
    struct idrv *d = of(h);
    if (!d)
        return 0;
    LRESULT r = d->proc(d->id, h, DRV_CLOSE, a, b);
    d->used = 0;
    if (!users(d->mod)) {
        d->proc(0, h, DRV_DISABLE, 0, 0);
        d->proc(0, h, DRV_FREE, 0, 0);
    }
    FreeLibrary(d->mod);
    return r;
}

EXPORT HMODULE WINAPI GetDriverModuleHandle(HDRVR h)
{
    struct idrv *d = of(h);
    return d ? d->mod : NULL;
}

EXPORT HMODULE WINAPI DrvGetModuleHandle(HDRVR h) { return GetDriverModuleHandle(h); }

EXPORT LRESULT WINAPI DefDriverProc(DWORD_PTR id, HDRVR h, UINT m, LPARAM a, LPARAM b)
{
    switch (m) {
    case DRV_LOAD: case DRV_FREE: case DRV_OPEN: case DRV_CLOSE:
    case DRV_ENABLE: case DRV_DISABLE:
        return 1;
    }
    return 0;
}

PROCESS_END void driver_process_end(DWORD pid)
{
    for (int i = 0; i < MAX_DRV; i++)
        if (drv[i].pid == pid)
            drv[i].used = 0;            /* the DLLs go with the process */
}
