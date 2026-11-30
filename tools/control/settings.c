/* SPDX-License-Identifier: GPL-2.0-or-later
 * Control panel settings in the registry (see settings.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "../drvinst/install.h"
#include "../../common/reg.h"

#define DISPLAY_KEY "HKLM\\Config\\0001\\Display\\Settings"
#define MOUSE_KEY "HKCU\\Control Panel\\Mouse"
#define SOUND_KEY "HKCU\\Software\\Microsoft\\Multimedia\\Sound Mapper"
#define CLASS_KEY "HKLM\\System\\CurrentControlSet\\Services\\Class"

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
