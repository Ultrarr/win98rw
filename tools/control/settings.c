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

int cpl_devices(struct cpl_dev *out, int max, const char *cls)
{
    int n = 0;
    struct rkey *e = reg_open_path("HKLM\\Enum", 0), *ck = reg_open_path(CLASS_KEY, 0);
    for (struct rkey *en = e ? e->child : 0; en; en = en->next)
        for (struct rkey *dv = en->child; dv; dv = dv->next)
            for (struct rkey *in = dv->child; in; in = in->next) {
                const char *drv = reg_str(in, "Driver"), *c = reg_str(in, "Class");
                if (!drv || (cls && (!c || cfg_stricmp(c, cls))))
                    continue;
                if (n >= max)
                    return n;
                struct cpl_dev *d = &out[n++];
                snprintf(d->id, sizeof d->id, "%s\\%s\\%s", en->name, dv->name, in->name);
                cp(d->desc, sizeof d->desc, reg_str(in, "DeviceDesc"));
                cp(d->cls, sizeof d->cls, c);
                cp(d->key, sizeof d->key, drv);
                struct rkey *dk = reg_open(ck, drv, 0);
                const char *f = reg_str(dk, "Driver");
                cp(d->file, sizeof d->file, f ? f : reg_str(dk, "DevLoader"));
            }
    return n;
}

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

int cpl_get_joy(int n, struct joy_hwconfig *c)
{
    char v[32];
    snprintf(v, sizeof v, "Joystick%dConfiguration", n);
    struct rval *r = reg_value(reg_open_path("HKLM\\" JOY_REG_CURRENT, 0), v);
    memset(c, 0, sizeof *c);
    if (!r || r->len != sizeof *c)
        return 0;
    memcpy(c, r->data, sizeof *c);
    return 1;
}

void cpl_set_joy(int n, const struct joy_hwconfig *c)
{
    char v[32];
    snprintf(v, sizeof v, "Joystick%dConfiguration", n);
    struct rkey *k = reg_open_path("HKLM\\" JOY_REG_CURRENT, c != 0);
    if (!k)
        return;
    if (c)
        reg_set(k, v, 3 /* REG_BINARY */, c, sizeof *c);
    else
        reg_delete_value(k, v);
}
