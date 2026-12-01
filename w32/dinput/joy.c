/* Joysticks for DirectInput: the game port joysticks WINMM knows (joy*,
 * w32/winmm/joy.c), with their calibration. Each configured joystick is a
 * device kind: X and Y, a throttle (Z) and a rudder (Rz) when it has
 * them, its buttons; absolute axes 0..65535 before the device's range,
 * dead zone and saturation (dev.c). The device is polled (Poll).
 *
 * Our choices (docs/directx/dinput.md): the instance GUID of joystick n is
 * GUID_Joystick with n added to its first field, and the product GUID is
 * the same; GUID_Joystick itself names joystick 1. The list of joysticks
 * is read again at each enumeration; a device keeps the objects it was
 * made with. A joystick that does not answer cannot be acquired
 * (DIERR_UNPLUGGED); one that stops answering while acquired is lost
 * (DIERR_INPUTLOST).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "di.h"
#include <mmsystem.h>
#include <mmddk.h>
#include "../../common/joy.h"

static MMRESULT (WINAPI *j_caps)(UINT_PTR, LPJOYCAPSA, UINT);
static MMRESULT (WINAPI *j_pos)(UINT, LPJOYINFOEX);

static int winmm(void)
{
    static int done;
    if (!done) {
        done = 1;
        HMODULE m = LoadLibraryA("WINMM.DLL");
        if (m) {
            j_caps = (void *)GetProcAddress(m, "joyGetDevCapsA");
            j_pos = (void *)GetProcAddress(m, "joyGetPosEx");
        }
    }
    return j_caps && j_pos;
}

#define FLAGS (JOY_RETURNX | JOY_RETURNY | JOY_RETURNZ | JOY_RETURNR | JOY_RETURNBUTTONS)

static int read_joy(int id, JOYINFOEX *e)
{
    memset(e, 0, sizeof *e);
    e->dwSize = sizeof *e;
    e->dwFlags = FLAGS;
    return winmm() && j_pos((UINT)id, e) == JOYERR_NOERROR;
}

/* a kind with its objects; which of JOYINFOEX's axes (0 X .. 3 R) or
 * which button (8 + n) each object reads */
struct jkind {
    struct dikind k;
    GUID guid;
    char name[MAXPNAMELEN];
    struct diobj obj[8];
    signed char src[8];
    DWORD type;                     /* JOY_HW_* */
};
static struct jkind *cur[2];

static int joy_attached(const struct dikind *k)
{
    JOYINFOEX e;
    return read_joy(k->joy - 1, &e);
}

static const struct jkind *JK(const struct didev *d) { return (const struct jkind *)d->k; }

/* a reading into the state (and the buffer while acquired) */
static void feed(struct didev *d, const JOYINFOEX *e)
{
    const struct jkind *j = JK(d);
    const DWORD *pos = &e->dwXpos;
    DWORD ms = 0, seq = 0;
    for (int i = 0; i < d->k->nobj; i++) {
        int s = j->src[i];
        DWORD v = s < 8 ? pos[s] : (e->dwButtons >> (s - 8) & 1) ? 0x80 : 0;
        if (v == d->jraw[i])
            continue;
        if (!ms) {
            ms = GetTickCount();
            seq = di_seq();
        }
        d->jraw[i] = v;
        di_input(d, i, (LONG)v, ms, seq);
    }
}

static HRESULT joy_acquire(struct didev *d)
{
    JOYINFOEX e;
    if (!read_joy(d->k->joy - 1, &e))
        return DIERR_UNPLUGGED;
    for (int i = 0; i < 8; i++)
        d->jraw[i] = 0xFFFFFFFFu;
    feed(d, &e);                    /* not acquired yet: the state only */
    return DI_OK;
}

static void joy_poll(struct didev *d)
{
    JOYINFOEX e;
    if (!read_joy(d->k->joy - 1, &e)) {
        d->dropped = 1;             /* unplugged: dev.c makes it lost */
        return;
    }
    feed(d, &e);
}

static void add(struct jkind *j, const GUID *g, DWORD type, DWORD flags, WORD ofs, const char *name, int src)
{
    int n = j->k.nobj++;
    j->obj[n].guid = g;
    j->obj[n].type = type;
    j->obj[n].flags = flags;
    j->obj[n].ofs = ofs;
    strncpy_(j->obj[n].name, name, sizeof j->obj[n].name);
    j->src[n] = (signed char)src;
}

/* the configuration's type, for the device type */
static DWORD hw_type(int id, DWORD *hwsflags)
{
    JOYREGHWCONFIG c;
    HKEY k;
    *hwsflags = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, JOY_REG_CURRENT, 0, KEY_READ, &k))
        return JOY_HW_2A_4B_GENERIC;
    char v[32];
    snprintf_(v, sizeof v, "Joystick%dConfiguration", id + 1);
    DWORD len = sizeof c, t;
    LONG r = RegQueryValueExA(k, v, NULL, &t, (BYTE *)&c, &len);
    RegCloseKey(k);
    if (r || len != sizeof c)
        return JOY_HW_2A_4B_GENERIC;
    *hwsflags = c.hws.dwFlags;
    return c.dwType;
}

static struct jkind *make(int id, const JOYCAPSA *c)
{
    struct jkind *j = mem_alloc(sizeof *j);
    if (!j)
        return NULL;
    DWORD f;
    j->type = hw_type(id, &f);
    j->guid = GUID_Joystick;
    j->guid.Data1 += (DWORD)id;
    strncpy_(j->name, c->szPname, sizeof j->name);
    struct dikind *k = &j->k;
    k->guid = &j->guid;
    k->name = j->name;
    k->usage_page = 1;
    if (f & JOY_HWS_ISGAMEPAD) {
        k->type7 = DIDEVTYPE_JOYSTICK | (DIDEVTYPEJOYSTICK_GAMEPAD << 8);
        k->type8 = DI8DEVTYPE_GAMEPAD | (DI8DEVTYPEGAMEPAD_STANDARD << 8);
        k->usage = 5;
    } else if (f & JOY_HWS_ISYOKE) {
        k->type7 = DIDEVTYPE_JOYSTICK | (DIDEVTYPEJOYSTICK_FLIGHTSTICK << 8);
        k->type8 = DI8DEVTYPE_FLIGHT | (DI8DEVTYPEFLIGHT_YOKE << 8);
        k->usage = 4;
    } else {
        k->type7 = DIDEVTYPE_JOYSTICK | (DIDEVTYPEJOYSTICK_TRADITIONAL << 8);
        k->type8 = DI8DEVTYPE_JOYSTICK | (DI8DEVTYPEJOYSTICK_STANDARD << 8);
        k->usage = 4;
    }
    DWORD asp = DIDOI_ASPECTPOSITION;
    add(j, &GUID_XAxis, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(0), asp, DIJOFS_X, "X Axis", 0);
    add(j, &GUID_YAxis, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(1), asp, DIJOFS_Y, "Y Axis", 1);
    if (c->wCaps & JOYCAPS_HASZ)
        add(j, &GUID_ZAxis, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(2), asp, DIJOFS_Z, "Throttle", 2);
    if (c->wCaps & JOYCAPS_HASR)
        add(j, &GUID_RzAxis, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(5), asp, DIJOFS_RZ, "Rudder", 3);
    k->axes = (DWORD)k->nobj;
    UINT nb = c->wNumButtons < 4 ? c->wNumButtons : 4;
    for (UINT b = 0; b < nb; b++) {
        char name[16];
        snprintf_(name, sizeof name, "Button %u", b + 1);
        add(j, &GUID_Button, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(b), 0, (WORD)DIJOFS_BUTTON(b), name, 8 + (int)b);
    }
    k->buttons = nb;
    k->obj = j->obj;
    k->attached = joy_attached;
    k->acquire = joy_acquire;
    k->poll = joy_poll;
    k->polled = 1;
    k->joy = id + 1;
    return j;
}

/* the configured joysticks, again: a kind changes only when the
 * joystick's description did (an old kind stays for its devices) */
int joy_kinds(const struct dikind **list, int max)
{
    int n = 0;
    for (int id = 0; id < 2; id++) {
        JOYCAPSA c;
        if (!winmm() || j_caps((UINT_PTR)id, &c, sizeof c) != JOYERR_NOERROR)
            continue;
        struct jkind *j = cur[id];
        DWORD f;
        if (!j || strcmp_(j->name, c.szPname) || j->k.buttons != (c.wNumButtons < 4 ? c.wNumButtons : 4) ||
            j->k.axes != c.wNumAxes || j->type != hw_type(id, &f)) {
            struct jkind *nj = make(id, &c);
            if (nj)
                cur[id] = j = nj;   /* the old one is left to its devices */
        }
        if (j && n < max)
            list[n++] = &j->k;
    }
    return n;
}

/* GUID_Joystick is joystick 1 */
const struct dikind *joy_by_guid(REFGUID g)
{
    if (!same_guid(g, &GUID_Joystick))
        return NULL;
    const struct dikind *list[2];
    int n = joy_kinds(list, 2);
    return n && list[0]->joy == 1 ? list[0] : NULL;
}
