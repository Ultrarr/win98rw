/* GDI32.DLL for win98rw: Image Color Management. Windows 98 SE without a
 * color management module (ICM32.DLL, MSCMS.DLL, installed by the programs
 * that need them) keeps color spaces and profile names, and matches no
 * color: ICM cannot be turned on. That is what is here. Measured with
 * tools/apiprobe, group "colours".
 *
 * A color space is a handle of the object table, but none of the object
 * calls takes it (GetObject, SelectObject, DeleteObject).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

#define LCS_MAGIC 0x50534F43        /* LCS_SIGNATURE, 'PSOC' */

static BOOL no(DWORD err)
{
    SetLastError(err);
    return FALSE;
}

/* the profile every DC starts with; the file need not be there */
static const char *srgb_profile(void)
{
    static char path[MAX_PATH];
    if (!path[0]) {
        GetWindowsDirectoryA(path, MAX_PATH - 48);
        lstrcatA(path, "\\system\\color\\sRGB Color Space Profile.icm");
    }
    return path;
}

/* the color space of every new DC: sRGB */
static HANDLE default_space(void)
{
    static HANDLE h;
    static LOGCOLORSPACEA l = {
        LCS_MAGIC, 0x400, sizeof l, LCS_CALIBRATED_RGB, LCS_GM_IMAGES,
        { { 0x6B91, 0x3DB8, 0x070E }, { 0x5793, 0xA9BA, 0x1BF4 }, { 0x38AA, 0x188E, 0x12888 } },
        0x1CCCD, 0x1CCCD, 0x1CCCD, ""
    };
    if (!h && (h = obj_new(O_CSPACE)) != NULL) {
        lstrcpyA(l.lcsFilename, srgb_profile());
        obj_get(h, 0)->u.cspace = &l;
        obj_get(h, 0)->stock = 1;
    }
    return h;
}

EXPORT HCOLORSPACE WINAPI CreateColorSpaceA(LPLOGCOLORSPACEA l)
{
    if (!l || l->lcsSignature != LCS_MAGIC || l->lcsVersion != 0x400 || l->lcsSize < sizeof *l ||
        (l->lcsIntent != LCS_GM_BUSINESS && l->lcsIntent != LCS_GM_GRAPHICS && l->lcsIntent != LCS_GM_IMAGES &&
         l->lcsIntent != LCS_GM_ABS_COLORIMETRIC)) {
        no(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    LOGCOLORSPACEA *own = mem_alloc(sizeof *own);
    HANDLE h = own ? obj_new(O_CSPACE) : NULL;
    if (!h) {
        mem_free(own);
        no(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    *own = *l;
    own->lcsSize = sizeof *own;
    obj_get(h, 0)->u.cspace = own;
    return h;
}

/* some DC has it, now or in what SaveDC kept */
static int selected(HANDLE h)
{
    for (int i = 0; i < obj_top; i++)
        if (objs[i].type == O_DC || objs[i].type == O_MEMDC)
            for (const struct dc *d = objs[i].u.dc; d; d = d->save_next)
                if (d->cspace == h)
                    return 1;
    return 0;
}

EXPORT BOOL WINAPI DeleteColorSpace(HCOLORSPACE h)
{
    struct gobj *o = obj_get(h, O_CSPACE);
    if (!o || o->stock)
        return no(ERROR_INVALID_PARAMETER);
    if (selected(h))
        return FALSE;
    mem_free(o->u.cspace);
    obj_free(o);
    return TRUE;
}

EXPORT HCOLORSPACE WINAPI GetColorSpace(HDC h)
{
    struct dc *d = dc_get(h);
    return !d ? NULL : d->cspace ? d->cspace : default_space();
}

EXPORT HCOLORSPACE WINAPI SetColorSpace(HDC h, HCOLORSPACE s)
{
    struct dc *d = dc_get(h);
    if (!d || !obj_get(s, O_CSPACE)) {
        no(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    HANDLE old = GetColorSpace(h);
    d->cspace = s;
    return old;
}

EXPORT BOOL WINAPI GetLogColorSpaceA(HCOLORSPACE h, LPLOGCOLORSPACEA l, DWORD n)
{
    struct gobj *o = obj_get(h, O_CSPACE);
    if (!o)
        return no(ERROR_INVALID_PARAMETER);
    if (n < sizeof *l)
        return no(ERROR_INSUFFICIENT_BUFFER);
    *l = *o->u.cspace;
    return TRUE;
}

/* the mode before, 0 on failure: ICM is always off */
EXPORT int WINAPI SetICMMode(HDC h, int mode)
{
    if (!dc_get(h))
        return no(ERROR_INVALID_PARAMETER);
    switch (mode) {
    case ICM_OFF: case ICM_QUERY: case ICM_DONE_OUTSIDEDC: return ICM_OFF;
    case ICM_ON: return no(2300);     /* ERROR_ICM_NOT_ENABLED, 2018 in newer headers */
    }
    return 0;
}

EXPORT BOOL WINAPI CheckColorsInGamut(HDC h, LPVOID c, LPVOID out, DWORD n) { return FALSE; }
EXPORT BOOL WINAPI ColorMatchToTarget(HDC h, HDC target, DWORD action)
{
    return dc_get(h) ? no(2308) : FALSE;    /* ERROR_COLORSPACE_MISMATCH */
}
EXPORT BOOL WINAPI ColorCorrectPalette(HDC h, HPALETTE p, DWORD first, DWORD n)
{
    return dc_get(h) && obj_get(p, O_PAL) ? TRUE : no(ERROR_INVALID_PARAMETER);
}

/* -------------------------------------------------------- profiles
 * A DC points to its profile's name; the names stay, each once, so SaveDC
 * needs no copy. */
struct pname { struct pname *next; char s[]; };

EXPORT BOOL WINAPI SetICMProfileA(HDC h, LPSTR name)
{
    static struct pname *names;
    struct dc *d = dc_get(h);
    struct pname *p;
    if (!d || !name)
        return no(ERROR_INVALID_PARAMETER);
    if (GetFileAttributesA(name) == INVALID_FILE_ATTRIBUTES)
        return FALSE;                       /* ERROR_FILE_NOT_FOUND; what is in it does not matter */
    for (p = names; p && lstrcmpA(p->s, name); p = p->next)
        ;
    if (!p) {
        p = mem_alloc(sizeof *p + strlen(name) + 1);
        if (!p)
            return no(ERROR_NOT_ENOUGH_MEMORY);
        lstrcpyA(p->s, name);
        p->next = names;
        names = p;
    }
    d->profile = p->s;
    return TRUE;
}

EXPORT BOOL WINAPI GetICMProfileA(HDC h, LPDWORD n, LPSTR out)
{
    struct dc *d = dc_get(h);
    if (!d || !n)
        return no(ERROR_INVALID_PARAMETER);
    const char *p = d->profile ? d->profile : srgb_profile();
    DWORD need = strlen(p) + 1, room = *n;
    *n = need;
    if (!out || room < need)
        return no(ERROR_INSUFFICIENT_BUFFER);
    lstrcpyA(out, p);
    return TRUE;
}

/* no color management module: no profiles to list or to register */
EXPORT int WINAPI EnumICMProfilesA(HDC h, ICMENUMPROCA fn, LPARAM lp)
{
    no(ERROR_DLL_NOT_FOUND);
    return -1;
}
EXPORT BOOL WINAPI UpdateICMRegKeyA(DWORD res, LPSTR id, LPSTR file, UINT cmd)
{
    return no(id || file ? ERROR_DLL_NOT_FOUND : ERROR_INVALID_PARAMETER);
}
