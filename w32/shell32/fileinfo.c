/* SHELL32.DLL for win98rw: file information (SHGetFileInfo), icons
 * (ExtractIcon and the shell's own icons) and the system image list.
 *
 * The shell's icons are SHELL32's resources (shell32.rc, pictures in
 * icons/), 32x32 and 16x16: folders, drives and file types by extension.
 * SHGFI_SYSICONINDEX hands out a COMCTL32 image list holding them, in the
 * order of the SI_* numbers.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "shell.h"
#include "../../tools/control/cplres.h"      /* its applets' icons */
#include "../lib/ahead.h"
#include <commctrl.h>

static HICON icons[2][SI_N];

/* SHELL32's icon resources (shell32.rc), loaded the first time they are
 * asked for; shared, so they stay for every program */
HICON shell_icon(int which, int small)
{
    if (which < 0 || which >= SI_N)
        which = SI_DOC;
    if (icons[small][which])
        return icons[small][which];
    int s = small ? 16 : 32;
    HICON h = LoadImageA(shell_inst, MAKEINTRESOURCEA(SI_ICON_BASE + which), IMAGE_ICON, s, s, LR_SHARED);
    if (!h)
        h = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    icons[small][which] = h;
    return h;
}

static HICON file_icon(const char *path, int n, int px, int *count, int wait);
static int ext_is(const char *path, const char *ext);

/* icon n of a program or DLL, or the .ICO file, that a link or a disc names */
static HICON named_icon(const char *file, int n, int px, int wait)
{
    return ext_is(file, "ico") ? LoadImageA(NULL, file, IMAGE_ICON, px, px, LR_LOADFROMFILE) : file_icon(file, n, px, NULL, wait);
}

/* ------------------------------------------------- system image list */

static HIMAGELIST sys_list[2];

static HIMAGELIST system_list(int small)
{
    if (sys_list[small])
        return sys_list[small];
    int s = small ? 16 : 32;
    HIMAGELIST l = ImageList_Create(s, s, ILC_COLORDDB | ILC_MASK, SI_N, 8);
    for (int i = 0; l && i < SI_N; i++)
        ImageList_ReplaceIcon(l, -1, shell_icon(i, small));
    void (WINAPI *share)(HIMAGELIST) = (void *)GetProcAddress(GetModuleHandleA("COMCTL32.DLL"), "W98RW_ImageListShare");
    if (share)
        share(l);
    sys_list[small] = l;
    return l;
}

/* The icon that the disc in a CD drive names in AUTORUN.INF ("icon=FILE" or
 * "icon=FILE,n"): its number in the system image lists, where it is added
 * once for each disc; SI_CDROM without one */
static int disc_icon(char letter, int wait)
{
    static struct { DWORD serial; int at; } seen[26];
    unsigned d = (unsigned)((letter | 0x20) - 'a');
    char root[4] = { letter, ':', '\\', 0 }, inf[] = "?:\\AUTORUN.INF", v[MAX_PATH], file[MAX_PATH];
    DWORD serial;
    if (d >= 26 || !GetVolumeInformationA(root, NULL, 0, &serial, NULL, NULL, NULL, 0))
        return SI_CDROM;
    if (seen[d].at && seen[d].serial == serial)
        return seen[d].at;
    seen[d].serial = serial;
    seen[d].at = SI_CDROM;
    inf[0] = letter;
    if (!GetPrivateProfileStringA("autorun", "icon", "", v, sizeof v, inf))
        return SI_CDROM;
    int n = 0;
    char *c = (char *)strchr_(v, ',');
    if (c) {
        *c++ = 0;
        n = num(c);
    }
    if (v[0] == '\\')
        root[2] = 0;
    snprintf_(file, sizeof file, "%s%s", v[0] && v[1] == ':' ? "" : root, v);
    HICON h[2];
    for (int s = 0; s < 2; s++)
        h[s] = named_icon(file, n, s ? 16 : 32, wait);
    if (h[0] && h[1] && system_list(0) && system_list(1)) {
        seen[d].at = ImageList_ReplaceIcon(system_list(0), -1, h[0]);
        ImageList_ReplaceIcon(system_list(1), -1, h[1]);
    }
    for (int s = 0; s < 2; s++)
        if (h[s])
            DestroyIcon(h[s]);
    return seen[d].at;
}

/* ------------------------------------------------------- SHGetFileInfo */

/* file types by extension: the icon of each */
static const struct { const char *ext; u8 si; } ext_icons[] = {
    { "exe", SI_PROGRAM }, { "com", SI_DOS }, { "pif", SI_DOS }, { "bat", SI_BATCH },
    { "txt", SI_TEXT }, { "log", SI_TEXT }, { "diz", SI_TEXT }, { "nfo", SI_TEXT },
    { "ini", SI_SETTINGS }, { "inf", SI_SETTINGS }, { "cfg", SI_SETTINGS },
    { "sys", SI_SYSTEM }, { "vxd", SI_SYSTEM }, { "drv", SI_SYSTEM }, { "386", SI_SYSTEM },
    { "dll", SI_LIBRARY }, { "ocx", SI_LIBRARY }, { "cpl", SI_LIBRARY }, { "reg", SI_REGISTRY },
    { "bmp", SI_IMAGE }, { "jpg", SI_IMAGE }, { "jpeg", SI_IMAGE }, { "gif", SI_IMAGE }, { "pcx", SI_IMAGE },
    { "png", SI_IMAGE }, { "tga", SI_IMAGE }, { "tif", SI_IMAGE }, { "ico", SI_IMAGE },
    { "wav", SI_WAVE }, { "voc", SI_WAVE }, { "au", SI_WAVE },
    { "mp3", SI_MUSIC }, { "mp2", SI_MUSIC }, { "mod", SI_MUSIC }, { "s3m", SI_MUSIC }, { "xm", SI_MUSIC },
    { "it", SI_MUSIC }, { "mid", SI_MIDI }, { "midi", SI_MIDI }, { "rmi", SI_MIDI },
    { "avi", SI_VIDEO }, { "mpg", SI_VIDEO }, { "mpeg", SI_VIDEO }, { "mov", SI_VIDEO },
    { "zip", SI_ARCHIVE }, { "arj", SI_ARCHIVE }, { "rar", SI_ARCHIVE }, { "lzh", SI_ARCHIVE },
    { "cab", SI_ARCHIVE }, { "7z", SI_ARCHIVE }, { "gz", SI_ARCHIVE },
    { "ttf", SI_FONT }, { "fon", SI_FONT }, { "fot", SI_FONT },
    { "hlp", SI_HELP }, { "chm", SI_HELP }, { "cda", SI_CDAUDIO },
};

static int icon_index(const char *path, DWORD attr)
{
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        if (path_is_drive(path)) {
            char root[4] = { path[0], ':', '\\', 0 };
            switch (GetDriveTypeA(root)) {
            case DRIVE_CDROM: return SI_CDROM;
            case DRIVE_RAMDISK: return SI_RAMDISK;
            case DRIVE_REMOVABLE: return (path[0] | 0x20) <= 'b' ? SI_FLOPPY : SI_REMOVABLE;
            }
            return (path[0] | 0x20) <= 'b' ? SI_FLOPPY : SI_DRIVE;
        }
        return SI_FOLDER;
    }
    const char *e = path_ext(path);
    if (e)
        for (unsigned i = 0; i < sizeof ext_icons / sizeof *ext_icons; i++)
            if (!stricmp_(e + 1, ext_icons[i].ext))
                return ext_icons[i].si;
    return SI_DOC;
}

static void type_name(const char *path, DWORD attr, char *out, unsigned n)
{
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        strncpy_(out, path_is_drive(path) ? "Local Disk" : "File Folder", n);
        return;
    }
    const char *e = path_ext(path);
    char cls[128];
    if (e && class_value(e, cls, sizeof cls) && class_value(cls, out, n))
        return;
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

static int ext_is(const char *path, const char *ext)
{
    const char *e = path_ext(path);
    return e && !stricmp_(e + 1, ext);
}

/* a shell link by its name (MFC opens a link's target instead of the link
 * only when the link's attributes say SFGAO_LINK) */
int path_is_link(const char *path) { return ext_is(path, "lnk"); }

/* A shell link's icon: the one the link names (a program's or DLL's, or an
 * .ICO file), else its target's; NULL if there is none */
static HICON link_icon(const char *path, int small, int wait)
{
    struct lnk_info *l = mem_alloc(sizeof *l);
    HICON h = NULL;
    SHFILEINFOA ti;
    if (l && lnk_get(path, l)) {
        int px = small ? 16 : 32;
        char file[MAX_PATH];
        if (l->icon[0] && ExpandEnvironmentStringsA(l->icon, file, sizeof file))
            h = named_icon(file, l->icon_idx, px, wait);
        /* the target is gone: the icon of its type */
        UINT f = SHGFI_ICON | (small ? SHGFI_SMALLICON : 0) |
                 (GetFileAttributesA(l->path) == INVALID_FILE_ATTRIBUTES ? SHGFI_USEFILEATTRIBUTES : 0);
        if (!h && l->path[0] && !path_is_link(l->path) && SHGetFileInfoA(l->path, 0, &ti, sizeof ti, f))
            h = ti.hIcon;
    }
    mem_free(l);
    return h;
}

/* h with the shortcut arrow in its lower left corner; h is used up */
static HICON with_arrow(HICON h, int small)
{
    int px = small ? 16 : 32;
    HICON arrow = LoadImageA(shell_inst, MAKEINTRESOURCEA(IDI_LINK), IMAGE_ICON, px, px, LR_SHARED), r = NULL;
    ICONINFO ii;
    if (!arrow || !GetIconInfo(h, &ii))
        return h;
    HDC dc = CreateCompatibleDC(NULL);
    if (dc && ii.hbmColor && ii.hbmMask) {
        HGDIOBJ old = SelectObject(dc, ii.hbmColor);
        DrawIconEx(dc, 0, 0, arrow, px, px, 0, NULL, DI_NORMAL);
        SelectObject(dc, ii.hbmMask);
        SetBkColor(dc, RGB(255, 255, 255));
        SetTextColor(dc, RGB(0, 0, 0));
        ICONINFO ai;
        if (GetIconInfo(arrow, &ai)) {      /* opaque where either one is */
            HDC m = CreateCompatibleDC(NULL);
            if (m) {
                HGDIOBJ om = SelectObject(m, ai.hbmMask);
                BitBlt(dc, 0, 0, px, px, m, 0, 0, SRCAND);
                SelectObject(m, om);
                DeleteDC(m);
            }
            DeleteObject(ai.hbmMask);
            if (ai.hbmColor)
                DeleteObject(ai.hbmColor);
        }
        SelectObject(dc, old);
        r = CreateIconIndirect(&ii);
    }
    if (dc)
        DeleteDC(dc);
    if (ii.hbmMask)
        DeleteObject(ii.hbmMask);
    if (ii.hbmColor)
        DeleteObject(ii.hbmColor);
    if (!r)
        return h;
    DestroyIcon(h);
    return r;
}

/* the icon CONTROL.EXE has for a page; NULL without it */
static HICON applet_icon(int page, int small, int wait)
{
    static const BYTE id[CPANEL_PAGES] = { IDI_CPL_DISPLAY, IDI_CPL_SOUND, IDI_CPL_MOUSE, IDI_CPL_DRIVERS,
                                           IDI_CPL_LANGUAGE, IDI_CPL_JOY, IDI_CONTROL, IDI_CPL_DEVICES };
    char exe[MAX_PATH];
    GetWindowsDirectoryA(exe, sizeof exe);
    path_add(exe, "CONTROL.EXE");
    return file_icon(exe, -id[page], small ? 16 : 32, NULL, wait);
}

EXPORT DWORD_PTR WINAPI SHGetFileInfoA(LPCSTR p, DWORD attr, SHFILEINFOA *fi, UINT cb, UINT f)
{
    int wait = DLL_WAITS();
    char path[MAX_PATH];
    if (f & SHGFI_PIDL) {
        if (p && pidl_path((LPCITEMIDLIST)p, "", path) && (!path[0] || cpanel_item(path) >= 0)) {
            /* My Computer, Control Panel and its applets */
            int s = (f & SHGFI_SMALLICON) != 0, c = path[0] ? cpanel_item(path) : -1;
            int si = c < 0 ? SI_MYCOMPUTER : SI_CONTROL;
            if (fi && cb >= sizeof *fi) {
                if (f & SHGFI_ICON)
                    fi->hIcon = (c > 0 ? applet_icon(c - 1, s, wait) : NULL);
                if ((f & SHGFI_ICON) && !fi->hIcon)
                    fi->hIcon = CopyIcon(shell_icon(si, s));
                if (f & (SHGFI_ICON | SHGFI_SYSICONINDEX))
                    fi->iIcon = si;
                if (f & SHGFI_ATTRIBUTES)
                    fi->dwAttributes = c < 0 ? SFGAO_FOLDER | SFGAO_HASSUBFOLDER | SFGAO_FILESYSANCESTOR
                                         : c ? APPLET_ATTRS : CPANEL_ATTRS;
                if (f & SHGFI_DISPLAYNAME) {
                    if (c < 0)
                        mycomp_name(fi->szDisplayName, sizeof fi->szDisplayName);
                    else
                        cpanel_name(c, fi->szDisplayName, sizeof fi->szDisplayName);
                }
                if (f & SHGFI_TYPENAME)
                    strncpy_(fi->szTypeName, c ? "" : "File Folder", sizeof fi->szTypeName);
            }
            return f & SHGFI_SYSICONINDEX ? (DWORD_PTR)system_list(s) : 1;
        }
        if (!SHGetPathFromIDListA((LPCITEMIDLIST)p, path))
            return 0;
    } else {
        if (!p)
            return 0;
        strncpy_(path, p, sizeof path);
    }
    if (!(f & SHGFI_USEFILEATTRIBUTES)) {
        if (f & SHGFI_ICON)
            file_ahead(wait, path, 0, path_is_link(path) ? 1024 : 0);
        DWORD a = path_is_drive(path) ? FILE_ATTRIBUTE_DIRECTORY : GetFileAttributesA(path);
        if (a == INVALID_FILE_ATTRIBUTES) {
            if (f & (SHGFI_DISPLAYNAME | SHGFI_TYPENAME | SHGFI_ATTRIBUTES | SHGFI_ICON | SHGFI_SYSICONINDEX))
                return 0;
            a = 0;
        }
        attr = a;
    }
    int idx = icon_index(path, attr);
    if (idx == SI_FOLDER && (f & SHGFI_OPENICON))
        idx = SI_FOLDER_OPEN;
    int small = (f & SHGFI_SMALLICON) != 0, own = 0;
    if (idx == SI_CDROM && !(f & SHGFI_USEFILEATTRIBUTES) && (f & (SHGFI_ICON | SHGFI_SYSICONINDEX)))
        idx = disc_icon(path[0], wait);
    if (idx >= SI_N && fi && cb >= sizeof *fi && (f & SHGFI_ICON)) {
        fi->hIcon = ImageList_GetIcon(system_list(small), idx, ILD_NORMAL);
        own = fi->hIcon != NULL;
    }
    if (fi && cb >= sizeof *fi && (f & SHGFI_ICON) && !(attr & FILE_ATTRIBUTE_DIRECTORY) &&
        !(f & SHGFI_USEFILEATTRIBUTES) && path_is_link(path)) {
        HICON h = link_icon(path, small, wait);
        if (h) {
            fi->hIcon = h;
            own = 1;
        }
        if (!(f & SHGFI_W98RW_NOARROW))
            f |= SHGFI_LINKOVERLAY;     /* always, as on Windows 98 */
    }
    if (fi && cb >= sizeof *fi) {
        if ((f & SHGFI_ICON) && !own) { /* a program: its own icon */
            fi->hIcon = idx == SI_PROGRAM && !(f & SHGFI_USEFILEATTRIBUTES) ? file_icon(path, 0, small ? 16 : 32, NULL, wait) : NULL;
            if (!fi->hIcon)
                fi->hIcon = CopyIcon(shell_icon(idx, small));
        }
        if ((f & SHGFI_ICON) && (f & SHGFI_LINKOVERLAY) && fi->hIcon)
            fi->hIcon = with_arrow(fi->hIcon, small);
        if (f & (SHGFI_ICON | SHGFI_SYSICONINDEX))
            fi->iIcon = idx;
        if (f & SHGFI_ATTRIBUTES)
            fi->dwAttributes = path_is_drive(path) ? drive_attrs(path) : (attr & FILE_ATTRIBUTE_DIRECTORY) ? SFGAO_FOLDER | SFGAO_FILESYSTEM | SFGAO_HASSUBFOLDER | SFGAO_FILESYSANCESTOR
                                                                  : SFGAO_FILESYSTEM | SFGAO_CANCOPY | SFGAO_CANMOVE | SFGAO_CANRENAME | SFGAO_CANDELETE |
                                                                    (path_is_link(path) ? SFGAO_LINK : 0);
        if (f & SHGFI_DISPLAYNAME) {
            if (path_is_drive(path))
                drive_name(path, fi->szDisplayName, sizeof fi->szDisplayName);
            else
                strncpy_(fi->szDisplayName, path_leaf(path), sizeof fi->szDisplayName);
        }
        if (f & SHGFI_TYPENAME)
            type_name(path, attr, fi->szTypeName, sizeof fi->szTypeName);
    }
    if (f & SHGFI_SYSICONINDEX)
        return (DWORD_PTR)system_list(small);
    if (f & SHGFI_EXETYPE) {
        idx = icon_index(path, attr);
        return idx == SI_PROGRAM ? MAKELONG(0x4550, 0x0400) : idx == SI_DOS || idx == SI_BATCH ? 0x5A4D : 0;
    }
    return 1;
}

/* ------------------------------------------------------------ icons */

/* An icon of a Win32 program or DLL file, read from its resources without
 * loading it: group icon number n (negative: the one with id -n) at px x px,
 * or with count set the number of group icons. Not a PE file or no such
 * icon: NULL (count 0). The resource section is read whole (at most
 * RES_MAX), as the data may lie past the directories. */
#define RES_MAX (4u << 20)
#define RES_DIR 0x80000000u

struct rsrc { const BYTE *p; DWORD len, rva; };

/* the entries of the directory at offset dir: their number, *e the first */
static int res_entries(const struct rsrc *r, DWORD dir, const DWORD **e)
{
    if (dir > r->len || r->len - dir < 16)
        return 0;
    const WORD *h = (const WORD *)(r->p + dir + 12);
    unsigned n = (unsigned)h[0] + h[1];
    if (n > (r->len - dir - 16) / 8)
        return 0;
    *e = (const DWORD *)(r->p + dir + 16);
    return (int)n;
}

/* entry id (id > 0) or number nth (id 0) of a directory: its offset word
 * (RES_DIR set: a subdirectory), or 0 */
static DWORD res_entry(const struct rsrc *r, DWORD dir, int id, int nth)
{
    const DWORD *e;
    int n = res_entries(r, dir, &e);
    for (int i = 0; i < n; i++)
        if (id ? !(e[2 * i] & RES_DIR) && (int)(e[2 * i] & 0xFFFF) == id : i == nth)
            return e[2 * i + 1];
    return 0;
}

/* the data under a name entry (a directory of languages: the first) */
static const BYTE *res_data(const struct rsrc *r, DWORD name, DWORD *size)
{
    if (!(name & RES_DIR))
        return NULL;
    DWORD lang = res_entry(r, name & ~RES_DIR, 0, 0);
    if (!lang || (lang & RES_DIR) || lang > r->len || r->len - lang < 16)
        return NULL;
    DWORD rva = *(const DWORD *)(r->p + lang);
    *size = *(const DWORD *)(r->p + lang + 4);
    if (rva < r->rva || rva - r->rva > r->len || *size > r->len - (rva - r->rva))
        return NULL;
    return r->p + (rva - r->rva);
}

/* wait: the program called (DLL_WAITS), others may run while the disk reads */
static HICON file_icon(const char *path, int n, int px, int *count, int wait)
{
    if (count)
        *count = 0;
    file_ahead(wait, path, 0, 1024);
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    HICON icon = NULL;
    BYTE hdr[1024], *buf = NULL;
    DWORD got = 0;
    if (!ReadFile(f, hdr, sizeof hdr, &got, NULL) || got < 0x40 || hdr[0] != 'M' || hdr[1] != 'Z')
        goto out;
    DWORD pe = *(const DWORD *)(hdr + 0x3C);
    if (pe > got || got - pe < 24 + 96 + 24 || memcmp(hdr + pe, "PE\0\0", 4))
        goto out;
    unsigned nsec = *(const WORD *)(hdr + pe + 6), opt = *(const WORD *)(hdr + pe + 20);
    const BYTE *oh = hdr + pe + 24, *sec = oh + opt;
    if (*(const WORD *)oh != 0x10B || opt < 96 + 24 || sec > hdr + got || (unsigned)(hdr + got - sec) / 40 < nsec)
        goto out;
    DWORD rva = *(const DWORD *)(oh + 96 + 16);
    for (unsigned i = 0; rva && i < nsec; i++, sec += 40) {
        DWORD va = *(const DWORD *)(sec + 12), raw = *(const DWORD *)(sec + 16), ptr = *(const DWORD *)(sec + 20);
        if (rva < va || rva - va >= raw)
            continue;
        struct rsrc r = { NULL, raw - (rva - va), rva };
        if (r.len > RES_MAX)
            r.len = RES_MAX;
        file_ahead(wait, path, ptr + (rva - va), r.len);
        if (!(buf = mem_alloc(r.len)) || SetFilePointer(f, (LONG)(ptr + (rva - va)), NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER ||
            !ReadFile(f, buf, r.len, &got, NULL) || got != r.len)
            break;
        r.p = buf;
        DWORD groups = res_entry(&r, 0, 14, 0), icons = res_entry(&r, 0, 3, 0);   /* RT_GROUP_ICON, RT_ICON */
        if (!(groups & RES_DIR) || !(icons & RES_DIR))
            break;
        const DWORD *e;
        if (count) {
            *count = res_entries(&r, groups & ~RES_DIR, &e);
            break;
        }
        DWORD g = n < 0 ? res_entry(&r, groups & ~RES_DIR, -n, 0) : res_entry(&r, groups & ~RES_DIR, 0, n), gsize, isize;
        const BYTE *gd = res_data(&r, g, &gsize);
        int id = gd && gsize >= 6 ? LookupIconIdFromDirectoryEx((PBYTE)gd, TRUE, px, px, 0) : -1;
        const BYTE *id_data = id >= 0 ? res_data(&r, res_entry(&r, icons & ~RES_DIR, id, 0), &isize) : NULL;
        if (id_data)
            icon = CreateIconFromResourceEx((PBYTE)id_data, isize, TRUE, 0x30000, px, px, 0);
        break;
    }
out:
    mem_free(buf);
    CloseHandle(f);
    return icon;
}

/* A program's or DLL's own icons; any other file (or a program without
 * icons) gives the shell's icon of its type, as the only one. */
EXPORT HICON WINAPI ExtractIconA(HINSTANCE h, LPCSTR file, UINT i)
{
    int wait = DLL_WAITS();
    char path[MAX_PATH];
    strncpy_(path, file ? file : "", sizeof path);
    DWORD a = GetFileAttributesA(path);
    if (a == INVALID_FILE_ATTRIBUTES)
        return NULL;
    if (i == 0xFFFFFFFF) {
        int count;
        file_icon(path, 0, 32, &count, wait);
        return (HICON)(UINT_PTR)(count ? count : 1);    /* the number of icons */
    }
    HICON r = file_icon(path, (int)i, 32, NULL, wait);
    return r || i ? r : CopyIcon(shell_icon(icon_index(path, a), 0));
}

EXPORT UINT WINAPI ExtractIconExA(LPCSTR file, int i, HICON *large, HICON *small, UINT n)
{
    int wait = DLL_WAITS();
    DWORD a = GetFileAttributesA(file);
    if (a == INVALID_FILE_ATTRIBUTES)
        return 0;
    int count;
    file_icon(file, 0, 32, &count, wait);
    if (i == -1)
        return count ? (UINT)count : 1;
    if (!n)
        return 0;
    if (count) {
        UINT got = 0;
        for (UINT k = 0; k < n; k++) {
            int at = i < 0 ? i : i + (int)k;
            if (i >= 0 && at >= count)
                break;
            if (large) large[k] = file_icon(file, at, 32, NULL, wait);
            if (small) small[k] = file_icon(file, at, 16, NULL, wait);
            got++;
            if (i < 0)
                break;
        }
        return got;
    }
    if (i)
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
