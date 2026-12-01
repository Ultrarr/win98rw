/* SHELL32.DLL for win98rw: file information (SHGetFileInfo), icons
 * (ExtractIcon and the shell's own icons) and the system image list.
 *
 * The shell's icons are drawn with GDI the first time they are asked for
 * (a folder, a document, a program window, a drive), 32x32 and 16x16.
 * SHGFI_SYSICONINDEX hands out a COMCTL32 image list holding them, in the
 * order of the SI_* numbers; COMCTL32 is loaded only then.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "shell.h"
#include <commctrl.h>

static HICON icons[2][SI_N];
static int mono;                /* drawing the mask: every shape black */

static void poly(HDC dc, const POINT *p, int n, COLORREF fill)
{
    HBRUSH b = CreateSolidBrush(mono ? RGB(0, 0, 0) : fill);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, GetStockObject(BLACK_PEN));
    Polygon(dc, p, n);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
}

static void box(HDC dc, int l, int t, int r, int b, COLORREF fill)
{
    POINT p[4] = { { l, t }, { r, t }, { r, b }, { l, b } };
    poly(dc, p, 4, fill);
}

/* the image at size s (32 or 16), scaled from a 32-unit design */
static void draw_icon(HDC dc, int which, int s)
{
#define S(v) ((v) * s / 32)
    switch (which) {
    case SI_FOLDER: {
        POINT tab[5] = { { S(2), S(8) }, { S(4), S(5) }, { S(12), S(5) }, { S(14), S(8) }, { S(2), S(8) } };
        poly(dc, tab, 5, RGB(255, 255, 0));
        box(dc, S(2), S(8), S(29), S(26), RGB(255, 255, 0));
        MoveToEx(dc, S(3), S(10), NULL);
        LineTo(dc, S(29), S(10));
        break;
    }
    case SI_DOC: {
        POINT pg[5] = { { S(7), S(2) }, { S(19), S(2) }, { S(25), S(8) }, { S(25), S(29) }, { S(7), S(29) } };
        poly(dc, pg, 5, RGB(255, 255, 255));
        POINT fold[3] = { { S(19), S(2) }, { S(19), S(8) }, { S(25), S(8) } };
        poly(dc, fold, 3, RGB(192, 192, 192));
        if (s >= 32)
            for (int y = 12; y < 27; y += 3) {
                MoveToEx(dc, S(10), S(y), NULL);
                LineTo(dc, S(22), S(y));
            }
        break;
    }
    case SI_PROGRAM:
        box(dc, S(2), S(4), S(29), S(27), RGB(255, 255, 255));
        box(dc, S(2), S(4), S(29), S(9), RGB(0, 0, 128));
        break;
    case SI_DRIVE:
    case SI_FLOPPY:
        if (which == SI_FLOPPY) {
            box(dc, S(4), S(4), S(27), S(27), RGB(64, 64, 64));
            box(dc, S(9), S(4), S(22), S(12), RGB(192, 192, 192));
            box(dc, S(8), S(17), S(23), S(27), RGB(255, 255, 255));
        } else {
            box(dc, S(2), S(11), S(29), S(22), RGB(192, 192, 192));
            box(dc, S(22), S(16), S(26), S(18), RGB(0, 255, 0));
        }
        break;
    }
#undef S
}

HICON shell_icon(int which, int small)
{
    if (which < 0 || which >= SI_N)
        which = SI_DOC;
    if (icons[small][which])
        return icons[small][which];
    int s = small ? 16 : 32;
    HDC scr = GetDC(NULL);
    HDC dc = CreateCompatibleDC(scr), mdc = CreateCompatibleDC(scr);
    HBITMAP color = CreateCompatibleBitmap(scr, s, s), mask = CreateBitmap(s, s, 1, 1, NULL);
    ReleaseDC(NULL, scr);
    /* the image on black, and the same shapes all black on white as the mask */
    HGDIOBJ oc = SelectObject(dc, color), om = SelectObject(mdc, mask);
    PatBlt(dc, 0, 0, s, s, BLACKNESS);
    draw_icon(dc, which, s);
    PatBlt(mdc, 0, 0, s, s, WHITENESS);
    mono = 1;
    draw_icon(mdc, which, s);
    mono = 0;
    SelectObject(dc, oc);
    SelectObject(mdc, om);
    DeleteDC(dc);
    DeleteDC(mdc);
    ICONINFO ii = { TRUE, 0, 0, mask, color };
    HICON h = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    icons[small][which] = h;
    return h;
}

/* ------------------------------------------------- system image list */

static HIMAGELIST sys_list[2];

static HIMAGELIST system_list(int small)
{
    if (sys_list[small])
        return sys_list[small];
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    if (!cc)
        return NULL;
    HIMAGELIST (WINAPI *create)(int, int, UINT, int, int) = (void *)GetProcAddress(cc, "ImageList_Create");
    int (WINAPI *replace)(HIMAGELIST, int, HICON) = (void *)GetProcAddress(cc, "ImageList_ReplaceIcon");
    if (!create || !replace)
        return NULL;
    int s = small ? 16 : 32;
    HIMAGELIST l = create(s, s, ILC_COLOR | ILC_MASK, SI_N, 8);
    for (int i = 0; l && i < SI_N; i++)
        replace(l, -1, shell_icon(i, small));
    sys_list[small] = l;
    return l;
}

/* ------------------------------------------------------- SHGetFileInfo */

static int icon_index(const char *path, DWORD attr)
{
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        if (path[0] && path[1] == ':' && (!path[2] || (path[2] == '\\' && !path[3])))
            return (path[0] | 0x20) <= 'b' ? SI_FLOPPY : SI_DRIVE;
        return SI_FOLDER;
    }
    const char *e = NULL;
    for (const char *p = path; *p; p++)
        if (*p == '.') e = p;
        else if (*p == '\\') e = NULL;
    if (e && (!stricmp_(e, ".exe") || !stricmp_(e, ".com") || !stricmp_(e, ".bat") || !stricmp_(e, ".pif")))
        return SI_PROGRAM;
    return SI_DOC;
}

static void type_name(const char *path, DWORD attr, char *out, unsigned n)
{
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        strncpy_(out, path[0] && path[1] == ':' && (!path[2] || !path[3]) ? "Local Disk" : "File Folder", n);
        return;
    }
    const char *e = NULL;
    for (const char *p = path; *p; p++)
        if (*p == '.') e = p;
        else if (*p == '\\') e = NULL;
    char cls[128];
    LONG len = sizeof cls;
    if (e && RegQueryValueA(HKEY_CLASSES_ROOT, e, cls, &len) == ERROR_SUCCESS && cls[0]) {
        len = (LONG)n;
        if (RegQueryValueA(HKEY_CLASSES_ROOT, cls, out, &len) == ERROR_SUCCESS && out[0])
            return;
    }
    if (e && (!stricmp_(e, ".exe") || !stricmp_(e, ".com"))) {
        strncpy_(out, "Application", n);
        return;
    }
    if (e && e[1]) {
        char up[16];
        unsigned i = 0;
        for (const char *p = e + 1; *p && i < sizeof up - 1; p++)
            up[i++] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
        up[i] = 0;
        snprintf_(out, n, "%s File", up);
    } else {
        strncpy_(out, "File", n);
    }
}

EXPORT DWORD_PTR WINAPI SHGetFileInfoA(LPCSTR p, DWORD attr, SHFILEINFOA *fi, UINT cb, UINT f)
{
    char path[MAX_PATH];
    if (f & SHGFI_PIDL) {
        if (!SHGetPathFromIDListA((LPCITEMIDLIST)p, path))
            return 0;
    } else {
        if (!p)
            return 0;
        strncpy_(path, p, sizeof path);
    }
    if (!(f & SHGFI_USEFILEATTRIBUTES)) {
        DWORD a = GetFileAttributesA(path);
        if (a == INVALID_FILE_ATTRIBUTES) {
            /* "C:\" style roots answer FILE_ATTRIBUTE_DIRECTORY */
            if (path[0] && path[1] == ':' && (!path[2] || (path[2] == '\\' && !path[3])))
                a = FILE_ATTRIBUTE_DIRECTORY;
            else if (f & (SHGFI_DISPLAYNAME | SHGFI_TYPENAME | SHGFI_ATTRIBUTES | SHGFI_ICON | SHGFI_SYSICONINDEX))
                return 0;
            else
                a = 0;
        }
        attr = a;
    }
    int idx = icon_index(path, attr);
    int small = (f & SHGFI_SMALLICON) != 0;
    if (fi && cb >= sizeof *fi) {
        if (f & SHGFI_ICON)
            fi->hIcon = CopyIcon(shell_icon(idx, small));
        if (f & (SHGFI_ICON | SHGFI_SYSICONINDEX))
            fi->iIcon = idx;
        if (f & SHGFI_ATTRIBUTES)
            fi->dwAttributes = (attr & FILE_ATTRIBUTE_DIRECTORY) ? SFGAO_FOLDER | SFGAO_FILESYSTEM | SFGAO_HASSUBFOLDER | SFGAO_FILESYSANCESTOR
                                                                  : SFGAO_FILESYSTEM | SFGAO_CANCOPY | SFGAO_CANMOVE | SFGAO_CANRENAME | SFGAO_CANDELETE;
        if (f & SHGFI_DISPLAYNAME) {
            const char *b = path;
            for (const char *q = path; *q; q++)
                if ((*q == '\\' || *q == '/') && q[1])
                    b = q + 1;
            strncpy_(fi->szDisplayName, b, sizeof fi->szDisplayName);
            if (path[0] && path[1] == ':' && (!path[2] || !path[3]))
                snprintf_(fi->szDisplayName, sizeof fi->szDisplayName, "(%c:)", path[0] & ~0x20);
        }
        if (f & SHGFI_TYPENAME)
            type_name(path, attr, fi->szTypeName, sizeof fi->szTypeName);
    }
    if (f & SHGFI_SYSICONINDEX)
        return (DWORD_PTR)system_list(small);
    if (f & SHGFI_EXETYPE) {
        idx = icon_index(path, attr);
        return idx == SI_PROGRAM ? MAKELONG(0x4550, 0x0400) : 0;
    }
    return 1;
}

/* ------------------------------------------------------------ icons */

EXPORT HICON WINAPI ExtractIconA(HINSTANCE h, LPCSTR file, UINT i)
{
    if (i == 0xFFFFFFFF)
        return (HICON)1;                    /* the number of icons */
    char path[MAX_PATH];
    strncpy_(path, file ? file : "", sizeof path);
    DWORD a = GetFileAttributesA(path);
    if (a == INVALID_FILE_ATTRIBUTES)
        return NULL;
    return CopyIcon(shell_icon(icon_index(path, a), 0));
}

EXPORT UINT WINAPI ExtractIconExA(LPCSTR file, int i, HICON *large, HICON *small, UINT n)
{
    if (i == -1)
        return 1;
    DWORD a = GetFileAttributesA(file);
    if (a == INVALID_FILE_ATTRIBUTES || !n)
        return 0;
    int idx = icon_index(file, a);
    if (large) large[0] = CopyIcon(shell_icon(idx, 0));
    if (small) small[0] = CopyIcon(shell_icon(idx, 1));
    return 1;
}

EXPORT HICON WINAPI ExtractAssociatedIconA(HINSTANCE h, LPSTR path, LPWORD i)
{
    HICON r = ExtractIconA(h, path, i ? *i : 0);
    return r ? r : CopyIcon(shell_icon(SI_DOC, 0));
}

EXPORT HICON WINAPI DuplicateIcon(HINSTANCE h, HICON i) { return CopyIcon(i); }
