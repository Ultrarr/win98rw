/* The joystick API (joy*) on the game port: the kernel reads port 201h
 * (vendor function 414h, kernel/input.c), common/joy.c turns the times
 * into positions with the calibration the registry keeps as Windows 98
 * does (JOYREGHWCONFIG, common/joy.h). Two joysticks: the port's second
 * stick is joystick 2 when joystick 1 does not use its axes and buttons.
 *
 * Our choices (docs/directx/dinput.md): with no configuration in the
 * registry at all, joystick 1 is a 2-axis, 4-button joystick when the
 * port answers on its X and Y; an axis without calibration calibrates
 * itself from what it sees; an id with no joystick configured is
 * JOYERR_PARMS, a configured one that does not answer JOYERR_UNPLUGGED.
 * No POV hats (the button-combination hats of some sticks are not
 * decoded).
 *
 * This is in the shared arena: the configuration and the self-calibration
 * are the same for every process; a capture belongs to one process.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include <mmddk.h>
#include "../../common/joy.h"
#include "../../common/vendor/drivers.h"

#define NJOY 16                     /* joyGetNumDevs: what the API can address */

struct jdev {
    int loaded, present, autocfg;
    JOYREGHWCONFIG c;
    char name[MAXPNAMELEN];
    struct joy_map m;
    unsigned mask;
    struct joy_auto au[4];
    UINT threshold;
    /* capture */
    DWORD cap_pid;
    HWND cap_hwnd;
    UINT cap_period;
    BOOL cap_changed;
    HANDLE cap_thread;
    volatile LONG cap_stop;
};
static struct jdev jd[2];
static DWORD deadzone = 5;          /* percent (JoystickUserValues) */
static volatile LONG jlock;         /* shared by the processes: a spin lock */

static void lock(void)
{
    while (InterlockedExchange(&jlock, 1))
        Sleep(0);
}

static void unlock(void) { InterlockedExchange(&jlock, 0); }

/* ------------------------------------------------------- the registry */

static LONG (WINAPI *r_open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
static LONG (WINAPI *r_query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
static LONG (WINAPI *r_close)(HKEY);

static int reg_fns(void)
{
    /* per process: the DLL's handle and addresses may differ (they do
     * not today, ADVAPI32 is at its base in every process) */
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    if (!a)
        return 0;
    r_open = (void *)GetProcAddress(a, "RegOpenKeyExA");
    r_query = (void *)GetProcAddress(a, "RegQueryValueExA");
    r_close = (void *)GetProcAddress(a, "RegCloseKey");
    return r_open && r_query && r_close;
}

static int reg_get(const char *key, const char *val, void *out, DWORD n, DWORD want)
{
    HKEY k;
    if (r_open(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k))
        return -1;                  /* no key */
    DWORD type = 0, len = n;
    LONG r = r_query(k, val, NULL, &type, out, &len);
    r_close(k);
    if (r)
        return -1;                  /* no value */
    return type == want || (want == REG_BINARY && type == REG_DWORD) ? (int)len : 0;
}

static unsigned read_port(unsigned mask, u16 t[4], u8 *buttons);

/* the configuration of both joysticks, once (again after joyConfigChanged) */
static void load(void)
{
    if (jd[0].loaded)
        return;
    int regok = reg_fns();
    for (int id = 0; id < 2; id++) {
        struct jdev *j = &jd[id];
        memset(&j->c, 0, sizeof j->c);
        memset(j->au, 0, sizeof j->au);
        j->present = j->autocfg = 0;
        j->name[0] = 0;
        char v[40];
        snprintf_(v, sizeof v, "Joystick%dConfiguration", id + 1);
        int n = regok ? reg_get(JOY_REG_CURRENT, v, &j->c, sizeof j->c, REG_BINARY) : -1;
        if (n == (int)sizeof j->c) {
            j->present = j->c.dwType != JOY_HW_NONE && (j->c.dwUsageSettings & JOY_US_PRESENT);
        } else if (n < 0 && id == 0) {
            j->autocfg = 1;         /* nothing configured: see if X and Y answer */
            j->c.dwType = JOY_HW_2A_4B_GENERIC;
            j->c.hws.dwNumButtons = 4;
            j->c.dwUsageSettings = JOY_US_PRESENT;
            u16 t[4];
            u8 b;
            j->present = read_port(0x3, t, &b) == 0x3;
        }
        if (!j->present)
            continue;
        j->mask = joy_map(id, j->c.hws.dwFlags, j->c.hws.dwNumButtons, j->c.dwUsageSettings, &j->m);
        /* the name: the OEM's, else the type's */
        char oem[64];
        snprintf_(v, sizeof v, "Joystick%dOEMName", id + 1);
        if (regok && reg_get(JOY_REG_CURRENT, v, oem, sizeof oem, REG_SZ) > 1) {
            char key[200];
            snprintf_(key, sizeof key, "%s\\%s", JOY_REG_OEM, oem);
            if (reg_get(key, "OEMName", j->name, sizeof j->name, REG_SZ) <= 1)
                j->name[0] = 0;
        }
        if (!j->name[0]) {
            const char *tn = joy_type_name(j->c.dwType);
            snprintf_(j->name, sizeof j->name, "%s", tn ? tn : "Game port joystick");
        }
        j->name[sizeof j->name - 1] = 0;
    }
    /* joystick 2 shares the port with joystick 1 */
    if (jd[1].present && jd[0].present && ((jd[0].mask & 0xC) || jd[0].m.nbuttons > 2))
        jd[1].present = 0;
    JOYREGUSERVALUES uv;
    if (regok && reg_get(JOY_REG_BASE, "JoystickUserValues", &uv, sizeof uv, REG_BINARY) == (int)sizeof uv)
        deadzone = uv.jpDeadZone.dwX <= 100 ? uv.jpDeadZone.dwX : 5;
    jd[0].loaded = 1;
}

static struct jdev *dev(UINT id)
{
    if (id >= 2)
        return NULL;
    lock();
    load();
    unlock();
    return jd[id].present ? &jd[id] : NULL;
}

/* ------------------------------------------------------- the readings */

/* the axes that answered (a mask), their times and the buttons (bit n:
 * the port's button n down) */
static unsigned read_port(unsigned mask, u16 t[4], u8 *buttons)
{
    u32 b = mask, c = 0, d = 0;
    if (vendor(W98RW_INPUT_GAMEPORT, &b, &c, &d, 0)) {
        t[0] = t[1] = t[2] = t[3] = JOY_NOAXIS;
        *buttons = 0;
        return 0;
    }
    t[0] = (u16)c;
    t[1] = (u16)(c >> 16);
    t[2] = (u16)d;
    t[3] = (u16)(d >> 16);
    *buttons = (u8)(~b >> 4 & 0xF);
    unsigned ok = 0;
    for (int i = 0; i < 4; i++)
        if (t[i] != JOY_NOAXIS)
            ok |= 1u << i;
    return ok;
}

/* axis k (X, Y, Z, R) of a reading as 0..65535 */
static DWORD axis_value(struct jdev *j, int k, const u16 t[4], DWORD flags)
{
    static const DWORD cal[4] = { JOY_ISCAL_XY, JOY_ISCAL_XY, JOY_ISCAL_Z, JOY_ISCAL_R };
    if (j->m.axis[k] < 0)
        return 0;
    u32 raw = t[(int)j->m.axis[k]];
    if (flags & JOY_RETURNRAWDATA)
        return raw;
    const JOYRANGE *r = &j->c.hwv.jrvHardware;
    const DWORD *mn = &r->jpMin.dwX, *mx = &r->jpMax.dwX, *ce = &r->jpCenter.dwX;
    u16 v;
    if (j->c.hwv.dwCalFlags & cal[k]) {
        v = joy_scale(raw, mn[k], ce[k], mx[k]);
    } else {
        joy_auto_seen(&j->au[k], raw);
        v = joy_scale(raw, j->au[k].min, j->au[k].center, j->au[k].max);
    }
    if (flags & JOY_USEDEADZONE)
        v = joy_deadzone(v, deadzone);
    return v;
}

static void info(JOYINFOEX *e, DWORD flags)
{
    memset(e, 0, sizeof *e);
    e->dwSize = sizeof *e;
    e->dwFlags = flags;
}

static MMRESULT get_pos(UINT id, JOYINFOEX *ji)
{
    struct jdev *j = dev(id);
    if (!j)
        return JOYERR_PARMS;
    u16 t[4];
    u8 b;
    unsigned ok = read_port(j->mask, t, &b);
    if ((ok & j->mask) != j->mask)
        return JOYERR_UNPLUGGED;
    DWORD f = ji->dwFlags;
    lock();
    DWORD *pos = &ji->dwXpos;       /* X, Y, Z, R are in this order */
    for (int k = 0; k < 4; k++)
        if (f & (JOY_RETURNX << k))
            pos[k] = axis_value(j, k, t, f);
    unlock();
    if (f & JOY_RETURNU)
        ji->dwUpos = 0;
    if (f & JOY_RETURNV)
        ji->dwVpos = 0;
    if (f & (JOY_RETURNPOV | JOY_RETURNPOVCTS))
        ji->dwPOV = JOY_POVCENTERED;
    if (f & JOY_RETURNBUTTONS) {
        DWORD bt = 0, n = 0;
        for (int i = 0; i < j->m.nbuttons; i++)
            if (b & (1u << j->m.button[i])) {
                bt |= 1u << i;
                n++;
            }
        ji->dwButtons = bt;
        ji->dwButtonNumber = n;
    }
    return JOYERR_NOERROR;
}

/* ------------------------------------------------------------ the API */

EXPORT UINT WINAPI joyGetNumDevs(void) { return NJOY; }

/* the caps as ANSI; the W version converts the names */
static MMRESULT caps(UINT_PTR id, JOYCAPSA *c)
{
    memset(c, 0, sizeof *c);
    snprintf_(c->szRegKey, sizeof c->szRegKey, "%s", JOY_REG_DRIVER);
    if (id == (UINT_PTR)-1)
        return JOYERR_NOERROR;      /* the registry key only */
    struct jdev *j = id < NJOY ? dev((UINT)id) : NULL;
    if (!j)
        return JOYERR_PARMS;
    c->wMid = MM_MICROSOFT;
    c->wPid = MM_PC_JOYSTICK;
    snprintf_(c->szPname, sizeof c->szPname, "%s", j->name);
    c->wXmax = c->wYmax = c->wZmax = c->wRmax = c->wUmax = c->wVmax = 65535;
    c->wNumButtons = (UINT)j->m.nbuttons;
    c->wPeriodMin = 10;
    c->wPeriodMax = 1000;
    c->wCaps = (j->m.axis[2] >= 0 ? JOYCAPS_HASZ : 0) | (j->m.axis[3] >= 0 ? JOYCAPS_HASR : 0);
    c->wMaxAxes = 4;
    c->wNumAxes = (UINT)j->m.naxes;
    c->wMaxButtons = 4;
    return JOYERR_NOERROR;
}

EXPORT MMRESULT WINAPI joyGetDevCapsA(UINT_PTR id, LPJOYCAPSA c, UINT n)
{
    if (!c || !n)
        return MMSYSERR_INVALPARAM;
    JOYCAPSA a;
    MMRESULT r = caps(id, &a);
    if (r == JOYERR_NOERROR)
        memcpy(c, &a, n < sizeof a ? n : sizeof a);
    return r;
}

EXPORT MMRESULT WINAPI joyGetDevCapsW(UINT_PTR id, LPJOYCAPSW c, UINT n)
{
    if (!c || !n)
        return MMSYSERR_INVALPARAM;
    JOYCAPSA a;
    MMRESULT r = caps(id, &a);
    if (r != JOYERR_NOERROR)
        return r;
    JOYCAPSW w;
    memset(&w, 0, sizeof w);
    w.wMid = a.wMid;
    w.wPid = a.wPid;
    wide_from(w.szPname, a.szPname, MAXPNAMELEN);
    /* the fields from wXmin to wMaxButtons are the same in A and W */
    memcpy(&w.wXmin, &a.wXmin, (char *)&a.szRegKey - (char *)&a.wXmin);
    wide_from(w.szRegKey, a.szRegKey, MAXPNAMELEN);
    memcpy(c, &w, n < sizeof w ? n : sizeof w);
    return JOYERR_NOERROR;
}

EXPORT MMRESULT WINAPI joyGetPosEx(UINT id, LPJOYINFOEX ji)
{
    if (!ji)
        return MMSYSERR_INVALPARAM;
    if (ji->dwSize != sizeof(JOYINFOEX))
        return JOYERR_PARMS;
    return get_pos(id, ji);
}

EXPORT MMRESULT WINAPI joyGetPos(UINT id, LPJOYINFO j)
{
    if (!j)
        return MMSYSERR_INVALPARAM;
    JOYINFOEX e;
    info(&e, JOY_RETURNX | JOY_RETURNY | JOY_RETURNZ | JOY_RETURNBUTTONS);
    MMRESULT r = get_pos(id, &e);
    if (r == JOYERR_NOERROR) {
        j->wXpos = e.dwXpos;
        j->wYpos = e.dwYpos;
        j->wZpos = e.dwZpos;
        j->wButtons = e.dwButtons & 0xF;
    }
    return r;
}

EXPORT MMRESULT WINAPI joyGetThreshold(UINT id, LPUINT t)
{
    if (!t)
        return MMSYSERR_INVALPARAM;
    struct jdev *j = dev(id);
    if (!j)
        return JOYERR_PARMS;
    *t = j->threshold;
    return JOYERR_NOERROR;
}

EXPORT MMRESULT WINAPI joySetThreshold(UINT id, UINT t)
{
    struct jdev *j = dev(id);
    if (!j)
        return JOYERR_PARMS;
    j->threshold = t;
    return JOYERR_NOERROR;
}

/* ------------------------------------------------------------ capture */

static DWORD WINAPI capture_thread(void *p)
{
    UINT id = (UINT)(UINT_PTR)p;
    struct jdev *j = &jd[id];
    BOOL (WINAPI *post)(HWND, UINT, WPARAM, LPARAM) = (void *)user32("PostMessageA");
    BOOL (WINAPI *is_window)(HWND) = (void *)user32("IsWindow");
    UINT mmove = id ? MM_JOY2MOVE : MM_JOY1MOVE, mz = id ? MM_JOY2ZMOVE : MM_JOY1ZMOVE;
    UINT mdown = id ? MM_JOY2BUTTONDOWN : MM_JOY1BUTTONDOWN, mup = id ? MM_JOY2BUTTONUP : MM_JOY1BUTTONUP;
    int first = 1;
    DWORD lx = 0, ly = 0, lz = 0, lb = 0;
    while (!j->cap_stop) {
        if (is_window && !is_window(j->cap_hwnd))
            break;
        JOYINFOEX e;
        info(&e, JOY_RETURNX | JOY_RETURNY | JOY_RETURNZ | JOY_RETURNBUTTONS);
        if (get_pos(id, &e) == JOYERR_NOERROR && post) {
            DWORD b = e.dwButtons & 0xF, ch = first ? 0 : b ^ lb;
            LPARAM xy = (LPARAM)(e.dwXpos & 0xFFFF) | (LPARAM)(e.dwYpos & 0xFFFF) << 16;
            if (ch & b)
                post(j->cap_hwnd, mdown, (WPARAM)((ch & b) << 8 | b), xy);
            if (ch & ~b)
                post(j->cap_hwnd, mup, (WPARAM)((ch & ~b) << 8 | b), xy);
            DWORD th = j->threshold;
            int moved = first || (DWORD)iabs((int)(e.dwXpos - lx)) > th || (DWORD)iabs((int)(e.dwYpos - ly)) > th;
            if (moved || !j->cap_changed) {
                post(j->cap_hwnd, mmove, b, xy);
                lx = e.dwXpos;
                ly = e.dwYpos;
            }
            if (j->m.axis[2] >= 0 && (first || (DWORD)iabs((int)(e.dwZpos - lz)) > th || !j->cap_changed)) {
                post(j->cap_hwnd, mz, b, (LPARAM)(e.dwZpos & 0xFFFF));
                lz = e.dwZpos;
            }
            lb = b;
            first = 0;
        }
        Sleep(j->cap_period);
    }
    j->cap_pid = 0;
    return 0;
}

EXPORT MMRESULT WINAPI joySetCapture(HWND h, UINT id, UINT period, BOOL changed)
{
    BOOL (WINAPI *is_window)(HWND) = (void *)user32("IsWindow");
    if (!h || (is_window && !is_window(h)))
        return JOYERR_PARMS;
    struct jdev *j = dev(id);
    if (!j)
        return JOYERR_PARMS;
    JOYINFOEX e;
    info(&e, JOY_RETURNX);
    if (get_pos(id, &e) != JOYERR_NOERROR)
        return JOYERR_UNPLUGGED;
    lock();
    if (j->cap_pid && is_window && is_window(j->cap_hwnd)) {
        unlock();
        return JOYERR_NOCANDO;      /* captured already */
    }
    j->cap_hwnd = h;
    j->cap_period = period < 10 ? 10 : period > 1000 ? 1000 : period;
    j->cap_changed = changed;
    j->cap_stop = 0;
    j->cap_pid = me();
    HANDLE t = CreateThread(NULL, 0, capture_thread, (void *)(UINT_PTR)id, 0, NULL);
    if (!t)
        j->cap_pid = 0;
    j->cap_thread = t;
    unlock();
    return t ? JOYERR_NOERROR : JOYERR_NOCANDO;
}

EXPORT MMRESULT WINAPI joyReleaseCapture(UINT id)
{
    struct jdev *j = dev(id);
    if (!j)
        return JOYERR_PARMS;
    lock();
    HANDLE t = j->cap_pid == me() ? j->cap_thread : NULL;
    j->cap_stop = 1;
    j->cap_thread = NULL;
    unlock();
    if (t) {
        WaitForSingleObject(t, 2000);
        CloseHandle(t);
    }
    return JOYERR_NOERROR;
}

/* the control panel changed the registry */
EXPORT MMRESULT WINAPI joyConfigChanged(DWORD f)
{
    if (f)
        return JOYERR_PARMS;
    lock();
    jd[0].loaded = 0;
    unlock();
    return JOYERR_NOERROR;
}
