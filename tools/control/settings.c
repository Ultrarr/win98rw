/* SPDX-License-Identifier: GPL-2.0-or-later
 * Control panel settings in the registry (see settings.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "../drvinst/install.h"
#include "../../common/reg.h"
#include "../../common/joy.h"

#define DISPLAY_KEY "HKLM\\Config\\0001\\Display\\Settings"
#define MOUSE_KEY "HKCU\\Control Panel\\Mouse"
#define DESKTOP_KEY "HKCU\\Control Panel\\Desktop"
#define COLORS_KEY "HKCU\\Control Panel\\Colors"
#define SOUND_KEY "HKCU\\Software\\Microsoft\\Multimedia\\Sound Mapper"
#define CLASS_KEY "HKLM\\System\\CurrentControlSet\\Services\\Class"
#define INTL_KEY "HKCU\\Control Panel\\International"
#define PRELOAD_KEY "HKCU\\Keyboard Layout\\Preload"
#define TOGGLE_KEY "HKCU\\Keyboard Layout\\Toggle"
#define CP_KEY "HKLM\\System\\CurrentControlSet\\Control\\Nls\\CodePage"
#define LAYOUT_EN 0x409u
#define LAYOUT_RU 0x419u
#define MAX_LAYOUTS 16

int cpl_load(const char *windir) { return drv_reg_load(windir); }
int cpl_save(const char *windir) { return drv_reg_save(windir); }

static int str_int(struct rkey *k, const char *name, int def)
{
    const char *s = reg_str(k, name);
    return s && *s ? atoi(s) : def;
}

/* the key fmt names, with s in it */
static struct rkey *open_fmt(const char *fmt, const char *s, int create)
{
    char p[240];
    snprintf(p, sizeof p, fmt, s);
    return reg_open_path(p, create);
}

static void set_int(struct rkey *k, const char *name, int v)
{
    char b[16];
    snprintf(b, sizeof b, "%d", v);
    reg_set_str(k, name, b);
}

void cpl_get_display(struct cpl_display *d)
{
    struct rkey *k = reg_open_path(DISPLAY_KEY, 0);
    const char *r = reg_str(k, "Resolution");
    d->w = 640;
    d->h = 480;
    if (r && strchr(r, ',')) {
        int w = atoi(r), h = atoi(strchr(r, ',') + 1);
        if (w > 0 && h > 0) {
            d->w = w;
            d->h = h;
        }
    }
    d->bpp = str_int(k, "BitsPerPixel", 8);
}

void cpl_set_display(const struct cpl_display *d)
{
    struct rkey *k = reg_open_path(DISPLAY_KEY, 1);
    char b[32];
    snprintf(b, sizeof b, "%d,%d", d->w, d->h);
    reg_set_str(k, "Resolution", b);
    set_int(k, "BitsPerPixel", d->bpp);
}

void cpl_get_desktop(struct cpl_desktop *d)
{
    struct rkey *k = reg_open_path(DESKTOP_KEY, 0);
    const char *w = reg_str(k, "Wallpaper");
    snprintf(d->wallpaper, sizeof d->wallpaper, "%s", w && cfg_stricmp(w, "(None)") ? w : "");
    d->style = str_int(k, "TileWallpaper", 0) == 1 ? CPL_WP_TILE
             : str_int(k, "WallpaperStyle", 0) == 2 ? CPL_WP_STRETCH : CPL_WP_CENTER;
    int r = 0, g = 128, b = 128;
    const char *c = reg_str(reg_open_path(COLORS_KEY, 0), "Background");
    int cr, cg, cb;
    if (c && sscanf(c, "%d %d %d", &cr, &cg, &cb) == 3 && cr >= 0 && cr < 256 && cg >= 0 && cg < 256 && cb >= 0 && cb < 256) {
        r = cr; g = cg; b = cb;
    }
    d->color = (unsigned long)r | (unsigned long)g << 8 | (unsigned long)b << 16;
}

void cpl_set_desktop(const struct cpl_desktop *d)
{
    struct rkey *k = reg_open_path(DESKTOP_KEY, 1);
    reg_set_str(k, "Wallpaper", d->wallpaper[0] ? d->wallpaper : "(None)");
    set_int(k, "TileWallpaper", d->style == CPL_WP_TILE);
    set_int(k, "WallpaperStyle", d->style == CPL_WP_STRETCH ? 2 : 0);
    char b[32];
    snprintf(b, sizeof b, "%lu %lu %lu", d->color & 0xff, d->color >> 8 & 0xff, d->color >> 16 & 0xff);
    reg_set_str(reg_open_path(COLORS_KEY, 1), "Background", b);
}

void cpl_get_mouse(struct cpl_mouse *m)
{
    struct rkey *k = reg_open_path(MOUSE_KEY, 0);
    m->speed = str_int(k, "MouseSpeed", 1);
    m->dblclick = str_int(k, "DoubleClickSpeed", 500);
    m->swap = str_int(k, "SwapMouseButtons", 0) != 0;
}

void cpl_set_mouse(const struct cpl_mouse *m)
{
    struct rkey *k = reg_open_path(MOUSE_KEY, 1);
    set_int(k, "MouseSpeed", m->speed);
    set_int(k, "DoubleClickSpeed", m->dblclick);
    set_int(k, "SwapMouseButtons", m->swap ? 1 : 0);
    /* acceleration thresholds that go with the speed, as Windows 98 sets */
    static const int t1[3] = { 0, 6, 4 }, t2[3] = { 0, 10, 12 };
    int s = m->speed < 0 ? 0 : m->speed > 2 ? 2 : m->speed;
    set_int(k, "MouseThreshold1", t1[s]);
    set_int(k, "MouseThreshold2", t2[s]);
}

void cpl_get_sound(char *desc, int cap)
{
    const char *s = reg_str(reg_open_path(SOUND_KEY, 0), "Playback");
    snprintf(desc, (size_t)cap, "%s", s ? s : "");
}

void cpl_set_sound(const char *desc)
{
    reg_set_str(reg_open_path(SOUND_KEY, 1), "Playback", desc);
}

static void cp(char *d, size_t cap, const char *s) { snprintf(d, cap, "%s", s ? s : ""); }

static int devices(struct cpl_dev *out, int max, const char *cls, int all)
{
    int n = 0;
    struct rkey *e = reg_open_path("HKLM\\Enum", 0), *ck = reg_open_path(CLASS_KEY, 0);
    for (struct rkey *en = e ? e->child : 0; en; en = en->next)
        for (struct rkey *dv = en->child; dv; dv = dv->next)
            for (struct rkey *in = dv->child; in; in = in->next) {
                const char *drv = reg_str(in, "Driver"), *c = reg_str(in, "Class");
                if ((!drv && !all) || (cls && (!c || cfg_stricmp(c, cls))))
                    continue;
                if (n >= max)
                    return n;
                struct cpl_dev *d = &out[n++];
                snprintf(d->id, sizeof d->id, "%s\\%s\\%s", en->name, dv->name, in->name);
                cp(d->desc, sizeof d->desc, reg_str(in, "DeviceDesc"));
                cp(d->cls, sizeof d->cls, c);
                cp(d->key, sizeof d->key, drv);
                struct rkey *dk = drv ? reg_open(ck, drv, 0) : 0;
                const char *f = reg_str(dk, "Driver");
                cp(d->file, sizeof d->file, f ? f : reg_str(dk, "DevLoader"));
            }
    return n;
}

int cpl_devices(struct cpl_dev *out, int max, const char *cls) { return devices(out, max, cls, 0); }
int cpl_all_devices(struct cpl_dev *out, int max) { return devices(out, max, 0, 1); }

/* ---------------------------------------------------------- language */

static unsigned long hex(const char *s) { return s ? strtoul(s, 0, 16) : 0; }

/* the Preload list in order ("1", "2", ...; gaps are skipped) */
static int preload(unsigned long *out)
{
    struct rkey *k = reg_open_path(PRELOAD_KEY, 0);
    int n = 0;
    char name[8];
    for (int i = 1; k && i <= MAX_LAYOUTS; i++) {
        snprintf(name, sizeof name, "%d", i);
        unsigned long v = hex(reg_str(k, name));
        if (v)
            out[n++] = v;
    }
    return n;
}

void cpl_get_lang(struct cpl_lang *l)
{
    unsigned long loc = hex(reg_str(reg_open_path(INTL_KEY, 0), "Locale")) & 0xFFFF;
    l->langid = (loc & 0x3FF) == (LAYOUT_RU & 0x3FF) ? (int)LAYOUT_RU : (int)LAYOUT_EN;
    l->hotkey = str_int(reg_open_path(TOGGLE_KEY, 0), "Hotkey", CPL_ALTSHIFT);
    if (l->hotkey < CPL_ALTSHIFT || l->hotkey > CPL_NOKEY)
        l->hotkey = CPL_ALTSHIFT;
    unsigned long lay[MAX_LAYOUTS];
    int n = preload(lay);
    l->russian = 0;
    for (int i = 0; i < n; i++)
        if ((lay[i] & 0xFFFF) == LAYOUT_RU)
            l->russian = 1;
    struct rkey *cp = reg_open_path(CP_KEY, 0);
    l->acp = str_int(cp, "ACP", 1252);
    l->oemcp = str_int(cp, "OEMCP", 437);
}

int cpl_set_lang(const struct cpl_lang *l)
{
    char b[16];
    snprintf(b, sizeof b, "%08X", l->langid == (int)LAYOUT_RU ? LAYOUT_RU : LAYOUT_EN);
    reg_set_str(reg_open_path(INTL_KEY, 1), "Locale", b);
    set_int(reg_open_path(TOGGLE_KEY, 1), "Hotkey",
            l->hotkey >= CPL_ALTSHIFT && l->hotkey <= CPL_NOKEY ? l->hotkey : CPL_ALTSHIFT);

    /* the layouts: the others as they were, then Russian */
    unsigned long old[MAX_LAYOUTS], lay[MAX_LAYOUTS];
    int n = preload(old), m = 0;
    for (int i = 0; i < n; i++)
        if ((old[i] & 0xFFFF) != LAYOUT_RU && m < MAX_LAYOUTS - 1)
            lay[m++] = old[i];
    if (!m)
        lay[m++] = LAYOUT_EN;
    if (l->russian)
        lay[m++] = LAYOUT_RU;
    struct rkey *k = reg_open_path(PRELOAD_KEY, 1);
    char name[8];
    for (int i = 1; i <= MAX_LAYOUTS; i++) {
        snprintf(name, sizeof name, "%d", i);
        if (i <= m) {
            snprintf(b, sizeof b, "%08lX", lay[i - 1]);
            reg_set_str(k, name, b);
        } else
            reg_delete_value(k, name);
    }

    if (l->langid != (int)LAYOUT_RU && !l->russian)
        return 0;
    struct rkey *cp = reg_open_path(CP_KEY, 1);
    if (str_int(cp, "ACP", 1252) == 1251)
        return 0;
    reg_set_str(cp, "ACP", "1251");
    reg_set_str(cp, "OEMCP", "866");
    return 1;
}

/* ---------------------------------------------------------- joysticks */

static const char *joy_value(int n)
{
    static char v[32];
    snprintf(v, sizeof v, "Joystick%dConfiguration", n);
    return v;
}

int cpl_get_joy(int n, struct joy_hwconfig *c)
{
    struct rval *r = reg_value(reg_open_path("HKLM\\" JOY_REG_CURRENT, 0), joy_value(n));
    memset(c, 0, sizeof *c);
    if (!r || r->len != sizeof *c)
        return 0;
    memcpy(c, r->data, sizeof *c);
    return 1;
}

void cpl_set_joy(int n, const struct joy_hwconfig *c)
{
    struct rkey *k = reg_open_path("HKLM\\" JOY_REG_CURRENT, c != 0);
    if (!k)
        return;
    if (c)
        reg_set(k, joy_value(n), REG_BINARY, c, sizeof *c);
    else
        reg_delete_value(k, joy_value(n));
}

/* ------------------------------------------------- win98rw's own switches */

#include "cplres.h"

/* To add a switch: a row here, its S_OPT_* id in cplres.h and three
 * strings in each language of control.rc (docs/SETTINGS.md). A choice's
 * default is never stored: picking it removes the value. */
#define CH(n, g, b, v, d) { #n, OPT_CHOICE, g, b, v, d, 0, 0, S_OPT_##n }
#define NUM(n, g, b, d, l, h) { #n, OPT_NUMBER, g, b, 0, d, l, h, S_OPT_##n }
#define TXT(n, g, b) { #n, OPT_TEXT, g, b, 0, 0, 0, 0, S_OPT_##n }
#define GEN OPT_GENERAL
#define ADV OPT_ADVANCED
const struct cpl_opt cpl_opts[] = {
    /* the kernel, read when it starts */
    CH(DISK, GEN, 1, "ON|BIOS", 0),
    CH(IDEDMA, GEN, 1, "AUTO|ON|OFF", 0),
    CH(IDE32, GEN, 1, "AUTO|OFF", 0),
    CH(FLOPPY, GEN, 1, "ON|OFF", 0),
    CH(DISKWAIT, GEN, 1, "ON|OFF", 0),
    NUM(VCACHE, GEN, 1, 256, 32, 4096),
    CH(USB, GEN, 1, "ON|OFF", 0),
    CH(PCCARD, GEN, 1, "AUTO|ON|OFF", 0),
    CH(P6EMU, GEN, 1, "1|0", 0),
    CH(SWAP, GEN, 1, "ON|OFF", 0),
    NUM(SWAPSIZE, GEN, 1, 32, 1, 1024),
    CH(SWAPGROW, GEN, 1, "ON|OFF", 0),
    CH(FILEPAGES, GEN, 1, "ON|OFF", 0),
    CH(EMS, GEN, 1, "ON|OFF", 0),
    TXT(UMB, GEN, 1),
    CH(SNDARB, GEN, 1, "ON|OFF", 0),
    CH(VCPI, GEN, 1, "ON|OFF", 0),
    CH(APM, GEN, 1, "ON|OFF", 0),
    CH(GART, GEN, 1, "AUTO|ON|OFF", 0),
    CH(ISAPNP, GEN, 1, "ON|OFF", 0),
    /* programs, read when one starts */
    CH(DOSRUN, GEN, 0, "AUTO|RAM|DISK|OFF", 3),
    CH(VMDPMI, GEN, 1, "ON|OFF", 0),
    NUM(VMDPMIMEM, GEN, 0, 0, 0, 1048576),
    NUM(VMXMS, GEN, 0, 0, 0, 1048576),
    CH(IMPORTS, GEN, 0, "lazy|strict", 0),
    CH(SOUND, GEN, 0, "auto|wdm|native|sb|wss|ac97|spk|none", 0),
    CH(MIDI, GEN, 0, "fm|mpu", 0),
    CH(FM, GEN, 0, "3|2|0", 0),
    NUM(PCSPK, GEN, 0, 64, 0, 149),
    CH(AC97, GEN, 0, "AUTO|48", 0),
    TXT(WSS, GEN, 1),
    CH(DMPORT, GEN, 0, "auto|synth|fm|mpu", 0),
    NUM(DMLATENCY, GEN, 0, 80, 20, 400),
    CH(TRUETYPE, GEN, 1, "1|0", 0),
    CH(DRAGFULL, GEN, 0, "AUTO|1|0", 0),
    CH(ACCEL, GEN, 0, "1|compat|0", 0),
    CH(HWCURSOR, GEN, 0, "1|0", 0),
    CH(OVERLAY, GEN, 0, "1|0", 0),
    CH(DDHAL, GEN, 0, "1|0", 0),
    CH(FPS, GEN, 0, "0|1|2|3", 0),
    CH(MODEX, GEN, 0, "0|1", 0),
    CH(D3DHAL, GEN, 0, "0|1", 0),
    NUM(D3DTEXMEM, GEN, 0, 0, 0, 262144),
    /* for testing and finding faults */
    TXT(VIDEO, ADV, 0),
    TXT(DISPLAY, ADV, 0),
    TXT(DRV16, ADV, 0),
    CH(IOS, ADV, 1, "ON|OFF", 0),
    TXT(SWAPFILE, ADV, 1),
    CH(NOPNPBIOS, ADV, 0, "0|1", 0),
    CH(DDCPU, ADV, 0, "auto|486|pentium|mmx", 0),
    CH(DSCPU, ADV, 0, "auto|486|pentium", 0),
    CH(D3DCPU, ADV, 0, "auto|486|pentium", 0),
    CH(D3DSPAN, ADV, 0, "auto|generic", 0),
    CH(DDOVERLAY, ADV, 0, "auto|soft", 0),
    CH(USBCON, ADV, 1, "ON|OFF", 0),
    CH(COM, ADV, 1, "ON|OFF|COM1|COM2|COM3|COM4", 0),
    CH(COMBAUD, ADV, 1, "115200|57600|38400|19200|9600", 0),
    CH(COMFLOW, ADV, 1, "AUTO|ON|OFF", 0),
    CH(COMLOG, ADV, 1, "ON|OFF", 0),
    CH(COMAGENT, ADV, 0, "ON|OFF", 0),
    NUM(COMWATCHDOG, ADV, 0, 0, 0, 3600),
    CH(COMBREAK, ADV, 1, "ON|OFF", 0),
    NUM(PANICREBOOT, ADV, 1, 0, 0, 3600),
    CH(LOGFILE, ADV, 1, "ON|OFF", 0),
    CH(TRACE, ADV, 1, "0|1|2", 0),
    CH(APITRACE, ADV, 0, "0|1", 0),
    CH(W16TRACE, ADV, 0, "0|1", 0),
    CH(DDTRACE, ADV, 0, "0|1", 0),
    CH(D3DTRACE, ADV, 0, "0|1", 0),
    CH(NTKTRACE, ADV, 1, "0|1|2", 0),
    CH(REGTRACE, ADV, 1, "0|1", 0),
    CH(VMMTRACE, ADV, 1, "0|1", 0),
    CH(LINKS, ADV, 1, "0|1", 0),
    CH(IFSLOG, ADV, 1, "0|1", 0),
    CH(IOSLOG, ADV, 1, "0|1", 0),
    CH(LFNLOG, ADV, 1, "0|1", 0),
    CH(USBLOG, ADV, 1, "0|1", 0),
    CH(VDSBDA, ADV, 1, "0|1", 0),
    CH(PMAPILOG, ADV, 1, "0|1", 0),
    CH(DPMITRACE, ADV, 1, "0|1", 0),
    NUM(PCSPKTAP, ADV, 0, 0, 0, 1000000),
};
const int cpl_nopts = sizeof cpl_opts / sizeof cpl_opts[0];

const struct cpl_opt *cpl_opt_find(const char *name)
{
    for (int i = 0; i < cpl_nopts; i++)
        if (!cfg_stricmp(cpl_opts[i].name, name))
            return &cpl_opts[i];
    return NULL;
}

int cpl_get_opt(const char *name, char *out, int cap)
{
    struct rval *v = reg_value(reg_open_path(CPL_OPT_KEY, 0), name);
    out[0] = 0;
    if (!v || cap < 12)
        return 0;
    if (v->type == REG_DWORD && v->len == 4) {
        unsigned x = v->data[0] | v->data[1] << 8 | v->data[2] << 16 | (unsigned)v->data[3] << 24;
        snprintf(out, (size_t)cap, "%u", x);
        return 1;
    }
    if (v->type != REG_SZ && v->type != REG_EXPAND_SZ)
        return 0;
    snprintf(out, (size_t)cap, "%.*s", (int)(v->len ? v->len - 1 : 0), (const char *)v->data);
    return out[0] != 0;
}

void cpl_set_opt(const char *name, const char *value)
{
    if (value && *value) {
        reg_set_str(reg_open_path(CPL_OPT_KEY, 1), name, value);
        return;
    }
    struct rkey *k = reg_open_path(CPL_OPT_KEY, 0);
    if (k)
        reg_delete_value(k, name);
}

int cpl_opt_choice(const struct cpl_opt *o, const char *value)
{
    if (!value || !*value)
        return o->def;
    const char *p = o->values;
    for (int i = 0; p && *p; i++) {
        const char *e = strchr(p, '|');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n == strlen(value) && !cfg_strnicmp(p, value, (uint32_t)n))
            return i;
        p = e ? e + 1 : 0;
    }
    return -1;
}

int cpl_list_item(const char *list, int i, char *out, int cap)
{
    out[0] = 0;
    while (list && i-- > 0) {
        list = strchr(list, '|');
        list = list ? list + 1 : 0;
    }
    if (!list)
        return 0;
    snprintf(out, (size_t)cap, "%.*s", (int)strcspn(list, "|"), list);
    return 1;
}

void cpl_opt_value(const struct cpl_opt *o, int i, char *out, int cap) { cpl_list_item(o->values, i, out, cap); }

/* a value of a key below Services\Class: a class key or a driver key */
static struct rkey *class_key(const char *key) { return key && *key ? open_fmt(CLASS_KEY "\\%s", key, 0) : 0; }
const char *cpl_driver_value(const char *key, const char *name) { return reg_str(class_key(key), name); }
const char *cpl_class_value(const char *cls, const char *name) { return reg_str(class_key(cls), name); }

/* ---------------------------------------------------- device manager */

#define DISABLE_KEY "HKCC\\Enum"     /* the hardware profile's device flags */

static struct rkey *enum_key(const char *id, int create) { return open_fmt("HKLM\\Enum\\%s", id, create); }

const char *cpl_hardware_id(const char *id)
{
    return reg_str(enum_key(id, 0), "HardwareID");
}

const char *cpl_profile(void)
{
    struct rkey *k = reg_predef(HKEY_CURRENT_CONFIG);
    return k ? k->name : "";
}

static struct rkey *profile_key(const char *id, int create) { return open_fmt(DISABLE_KEY "\\%s", id, create); }

static int flag_bit0(struct rkey *k, const char *name)
{
    struct rval *v = reg_value(k, name);
    return v && v->len >= 1 && (((const unsigned char *)v->data)[0] & 1);
}

int cpl_dev_disabled(const char *id)
{
    return flag_bit0(profile_key(id, 0), "CSConfigFlags") || flag_bit0(enum_key(id, 0), "ConfigFlags");
}

int cpl_set_dev_disabled(const char *id, int on)
{
    struct rkey *k = profile_key(id, on);
    struct rval *v = reg_value(k, "CSConfigFlags");
    if (on) {
        if (!v || !v->len) {
            const unsigned char disabled[4] = { 1 };
            return reg_set(k, "CSConfigFlags", REG_BINARY, disabled, sizeof disabled) == 0;
        }
        v->data[0] |= 1;
        return 1;
    }
    /* The global flag can be the only one, even without a profile key. */
    struct rval *c = reg_value(enum_key(id, 0), "ConfigFlags");
    if (c && c->len)
        c->data[0] &= (unsigned char)~1;
    if (v && v->len) {
        v->data[0] &= (unsigned char)~1;
        for (unsigned i = 0; i < v->len; i++)
            if (v->data[i])
                return 1;
        reg_delete_value(k, "CSConfigFlags");
    }
    return 1;
}

int cpl_new_device(const char *id, const char *desc)
{
    struct rkey *k = enum_key(id, 1);
    return k && !reg_set_str(k, "DeviceDesc", desc);
}

int cpl_remove_device_keys(const char *id)
{
    struct rkey *k = profile_key(id, 0), *e = enum_key(id, 0);
    if (k)
        reg_delete_key(k);
    if (!e)
        return 0;
    struct rkey *parent = e->parent;
    reg_delete_key(e);
    if (parent && !parent->child && !parent->vals)  /* the device id's key, with no instance left */
        reg_delete_key(parent);
    return 1;
}

static void add_file(char *out, int cap, const char *name)
{
    size_t n = strlen(out);
    snprintf(out + n, (size_t)cap - n, "%s%s", n ? ", " : "", name);
}

void cpl_driver_files(const char *key, char *out, int cap)
{
    out[0] = 0;
    struct rkey *dk = class_key(key);
    if (!dk)
        return;
    static const char *const vals[] = { "Driver", "DevLoader", "NTMPDriver", "PortDriver", "MiniPort" };
    for (unsigned i = 0; i < sizeof vals / sizeof vals[0]; i++) {
        const char *v = reg_str(dk, vals[i]);
        if (v && *v)
            add_file(out, cap, v);
    }
    struct rkey *ds = reg_open(dk, "Drivers", 0);    /* Drivers\<type>\<file> (multimedia drivers) */
    for (struct rkey *t = ds ? ds->child : 0; t; t = t->next)
        for (struct rkey *f = t->child; f; f = f->next)
            add_file(out, cap, f->name);
}
