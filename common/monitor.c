/* SPDX-License-Identifier: GPL-2.0-or-later
 * The monitor's registry keys and what follows from them (see monitor.h). */
#include "init.h"
#include "monitor.h"

#define CLASS_MONITOR "System\\CurrentControlSet\\Services\\Class\\Monitor"
#define CLASS_GUID "{4D36E96E-E325-11CE-BFC1-08002BE10318}"

/* ----------------------------------------------------------------- text */

/* s behind what b holds; 0 when it does not fit */
static int add(char *b, uint32_t cap, const char *s)
{
    uint32_t n = cfg_strlen(b), l = cfg_strlen(s);
    if (n + l >= cap)
        return 0;
    for (uint32_t i = 0; i <= l; i++)
        b[n + i] = s[i];
    return 1;
}

static void add_num(char *b, uint32_t cap, uint32_t v)
{
    char t[11];
    int i = 10;
    t[i] = 0;
    do
        t[--i] = (char)('0' + v % 10);
    while (v /= 10);
    add(b, cap, t + i);
}

static uint32_t digits(const char **s)
{
    uint32_t v = 0;
    for (; **s >= '0' && **s <= '9'; ++*s)
        if (v < 10000)
            v = v * 10 + (uint32_t)(**s - '0');
    return v;
}

static const char *blanks(const char *s)
{
    while (*s == ' ')
        s++;
    return s;
}

/* ----------------------------------------------------------------- EDID */

struct timing { uint32_t w, h, hz; };

/* the established timings: byte 35 from bit 7, byte 36 from bit 7, bit 7
 * of byte 37 */
static const struct timing established[17] = {
    { 720, 400, 70 }, { 720, 400, 88 }, { 640, 480, 60 }, { 640, 480, 67 }, { 640, 480, 72 }, { 640, 480, 75 },
    { 800, 600, 56 }, { 800, 600, 60 }, { 800, 600, 72 }, { 800, 600, 75 }, { 832, 624, 75 }, { 1024, 768, 43 },
    { 1024, 768, 60 }, { 1024, 768, 70 }, { 1024, 768, 75 }, { 1280, 1024, 75 }, { 1152, 870, 75 },
};
#define NTIMINGS (17 + 8 + 4)

int monitor_edid_ok(const uint8_t *e)
{
    for (int i = 0; i < 8; i++)
        if (e[i] != (i == 0 || i == 7 ? 0 : 0xFF))
            return 0;
    return 1;
}

/* Timing i of the block: 17 established, 8 standard, 4 detailed ones; 0
 * if it is not there. */
static int timing(const uint8_t *e, int i, struct timing *t)
{
    if (i < 17) {
        *t = established[i];
        return e[35 + i / 8] >> (7 - i % 8) & 1;
    }
    if (i < 25) {
        const uint8_t *p = e + 38 + 2 * (i - 17);
        if (p[0] <= 1)                  /* 01 01: unused */
            return 0;
        t->w = (p[0] + 31u) * 8;
        switch (p[1] >> 6) {
        case 0: t->h = e[18] == 1 && e[19] < 3 ? t->w : t->w * 10 / 16; break;
        case 1: t->h = t->w * 3 / 4; break;
        case 2: t->h = t->w * 4 / 5; break;
        default: t->h = t->w * 9 / 16; break;
        }
        t->hz = 60 + (p[1] & 0x1F);     /* Windows 98 SE drops the sixth bit */
        return 1;
    }
    const uint8_t *p = e + 54 + 18 * (i - 25);
    uint32_t clock = p[0] | (uint32_t)p[1] << 8;    /* 10 kHz */
    if (!clock)                         /* another descriptor */
        return 0;
    t->w = p[2] | (p[4] & 0xF0u) << 4;
    t->h = p[5] | (p[7] & 0xF0u) << 4;
    uint32_t total = (t->w + (p[3] | (p[4] & 0x0Fu) << 8)) * (t->h + (p[6] | (p[7] & 0x0Fu) << 8));
    if (!t->w || !t->h || !total)
        return 0;
    t->hz = clock * 10000 / total;      /* the interlace flag is not looked at */
    return 1;
}

/* the data of the display descriptor of this type (FCh name, FDh ranges) */
static INIT const uint8_t *descriptor(const uint8_t *e, uint8_t type)
{
    for (const uint8_t *p = e + 54; p < e + 126; p += 18)
        if (!p[0] && !p[1] && !p[2] && p[3] == type)
            return p + 5;
    return 0;
}

/* ------------------------------------------------------- the hardware key */

/* A driver key for the generic monitor: like the standard display adapter
 * (stdvga.c) without InfPath, so that an INF's driver can take its place. */
static INIT const char *generic_driver(struct rkey *ek, int ddc)
{
    struct rkey *ck = reg_open(reg_predef(HKEY_LOCAL_MACHINE), CLASS_MONITOR, 1);
    char drv[16] = "Monitor\\0000";
    uint32_t n = 0;
    if (!ck)
        return 0;
    if (!reg_str(ck, ""))
        reg_set_str(ck, "", "Monitors");
    if (!reg_str(ck, "Icon"))
        reg_set_str(ck, "Icon", "-1");
    if (!reg_str(ck, "Link"))
        reg_set_str(ck, "Link", CLASS_GUID);
    for (; n < 10000; n++) {
        for (uint32_t i = 0, v = n; i < 4; i++, v /= 10)
            drv[11 - i] = (char)('0' + v % 10);
        if (!reg_open(ck, drv + 8, 0))
            break;
    }
    struct rkey *k = n < 10000 ? reg_open(ck, drv + 8, 1) : 0;
    if (!k)
        return 0;
    const char *desc = ddc ? "Plug and Play Monitor" : "Default Monitor";
    reg_set_str(k, "DriverDesc", desc);
    reg_set_str(k, "MatchingDeviceId", ddc ? "*PNP09FF" : "Monitor\\Default_Monitor");
    if (ddc) {
        reg_set_str(k, "DPMS", "1");
        reg_set_str(k, "MaxResolution", "1600,1200");
    }
    reg_set_str(reg_open(k, ddc ? "MODES\\1600,1200" : "MODES\\640,480", 1), "", "");
    reg_set_str(ek, "HardwareID", ddc ? "*PNP09FF" : "Monitor\\Default_Monitor");
    reg_set_str(ek, "DeviceDesc", desc);
    reg_set_str(ek, "Mfg", "(Standard monitor types)");
    reg_set_str(ek, "Driver", drv);
    return reg_str(ek, "Driver");
}

int monitor_is_generic(const char *driver)
{
    if (!driver || cfg_strnicmp(driver, "Monitor\\", 8))
        return 0;
    struct rkey *k = reg_open(reg_open(reg_predef(HKEY_LOCAL_MACHINE), CLASS_MONITOR, 0), driver + 8, 0);
    const char *m = reg_str(k, "MatchingDeviceId");
    return m && (!cfg_stricmp(m, "*PNP09FF") || !cfg_stricmp(m, "Monitor\\Default_Monitor")) && !reg_str(k, "InfPath");
}

static INIT void edid_values(struct rkey *ek, const uint8_t *e)
{
    const uint8_t *d = descriptor(e, 0xFD);
    char b[64] = "";
    struct timing t, best = { 0, 0, 0 };
    reg_set(ek, "EDID", REG_BINARY, e, EDID_SIZE);
    if (d) {                            /* vertical min, max (Hz), horizontal min, max (kHz) */
        add_num(b, sizeof b, d[2]);
        add(b, sizeof b, "-");
        add_num(b, sizeof b, d[3]);
        add(b, sizeof b, ",");
        add_num(b, sizeof b, d[0]);
        add(b, sizeof b, "-");
        add_num(b, sizeof b, d[1]);
        add(b, sizeof b, ",+,+");
        reg_set_str(ek, "MonitorRanges", b);
    }
    for (int i = 0; i < NTIMINGS; i++)
        if (timing(e, i, &t) && t.w * t.h > best.w * best.h)
            best = t;
    if (best.w) {
        b[0] = 0;
        add_num(b, sizeof b, best.w);
        add(b, sizeof b, ",");
        add_num(b, sizeof b, best.h);
        reg_set_str(ek, "MaxResolution", b);
    }
    if (e[24] & 0xE0)                   /* standby, suspend or off by DPMS */
        reg_set_str(ek, "DPMS", "1");
    d = descriptor(e, 0xFC);
    if (d) {
        int n = 0;
        for (; n < 13 && d[n] != '\n' && d[n]; n++)
            b[n] = d[n] < ' ' || d[n] > '~' ? ' ' : (char)d[n];
        while (n && b[n - 1] == ' ')
            n--;
        b[n] = 0;
        if (n)
            reg_set_str(ek, "FriendlyName", b);
    }
}

INIT int monitor_node(char *id, uint32_t cap, const char *adapter, const uint8_t *edid)
{
    struct rkey *enumk = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Enum", 1);
    char inst[200] = "";
    if (!enumk || !cap || !add(inst, sizeof inst, adapter))
        return 0;
    for (char *p = inst; *p; p++)
        if (*p == '\\')
            *p = '_';
    id[0] = 0;
    if (edid) {                         /* EISA id: three letters of 5 bits, then the product */
        char pnp[8];
        uint32_t v = (uint32_t)edid[8] << 8 | edid[9], prod = edid[10] | (uint32_t)edid[11] << 8;
        for (int i = 0; i < 3; i++) {
            uint32_t c = v >> (10 - 5 * i) & 31;
            pnp[i] = (char)(c >= 1 && c <= 26 ? '@' + c : '_');
        }
        for (int i = 0; i < 4; i++)
            pnp[3 + i] = "0123456789ABCDEF"[prod >> (12 - 4 * i) & 15];
        pnp[7] = 0;
        if (!add(id, cap, "MONITOR\\") || !add(id, cap, pnp) || !add(id, cap, "\\") || !add(id, cap, inst))
            return 0;
    } else {
        struct rkey *mk = reg_open(enumk, "MONITOR", 0), *k = mk ? mk->child : 0, *last = 0;
        for (; k; k = k->next)
            if (reg_str(reg_open(k, inst, 0), "Driver"))
                last = k;
        if (!add(id, cap, "MONITOR\\") || !add(id, cap, last ? last->name : "DEFAULT_MONITOR") || !add(id, cap, "\\") ||
            !add(id, cap, last ? inst : "0001"))
            return 0;
    }
    struct rkey *ek = reg_open(enumk, id, 1);
    if (!ek)
        return 0;
    if (reg_str(ek, "Driver"))          /* known: nothing is written again */
        return 1;
    static const uint8_t caps[4] = { 0x14 }, flags[4] = { 0 };
    reg_set(ek, "Capabilities", REG_BINARY, caps, 4);
    reg_set(ek, "ConfigFlags", REG_BINARY, flags, 4);
    reg_set_str(ek, "Class", "Monitor");
    reg_set_str(ek, "ClassGUID", CLASS_GUID);
    reg_set_str(ek, "InitMonitorPowerState", "0f");
    if (edid)
        edid_values(ek, edid);
    return generic_driver(ek, edid != 0) != 0;
}

/* ------------------------------------------------------ the VDD's numbers */

/* "a-b" or "b" (then the low end stays as it was); what follows a decimal
 * point is dropped. 0 if there is no number. */
static int range(const char **s, uint32_t *lo, uint32_t *hi)
{
    const char *p = blanks(*s);
    if (*p < '0' || *p > '9')
        return 0;
    uint32_t a = digits(&p);
    if (*p == '.')
        p++, digits(&p);
    p = blanks(p);
    if (*p == '-') {
        p = blanks(p + 1);
        if (*p < '0' || *p > '9')
            return 0;
        *lo = a;
        a = digits(&p);
        if (*p == '.')
            p++, digits(&p);
        p = blanks(p);
    }
    *hi = a;
    *s = p;
    return 1;
}

static uint8_t polarity(const char **s)
{
    const char *p = blanks(*s);
    if (*p != ',')
        return 0;
    p = blanks(p + 1);
    uint8_t c = *p == '+' || *p == '-' ? (uint8_t)*p++ : 0;
    *s = p;
    return c;
}

/* Takes "hlo-hhi,vlo-vhi,hpol,vpol" (kHz, Hz) into o and widens *min and
 * *max by the rates it allows at h lines. 0 if s says nothing. */
static int ranges(struct monitor_info *o, const char *s, uint32_t h, uint32_t *min, uint32_t *max)
{
    uint32_t hlo = o->low_horz, hhi = 0, vlo = o->low_vert, vhi = 0;
    if (!s || !h || !range(&s, &hlo, &hhi) || *s++ != ',' || !range(&s, &vlo, &vhi))
        return 0;
    o->low_horz = (uint16_t)hlo;
    o->high_horz = (uint16_t)hhi;
    o->low_vert = (uint16_t)vlo;
    o->high_vert = (uint16_t)vhi;
    o->hsync_pol = polarity(&s);
    o->vsync_pol = polarity(&s);
    /* the lines of a frame with 5 % of blanking up to 600 lines, 8 % above */
    uint32_t lines100 = h * (h > 600 ? 108 : 105);
    uint32_t lo = hlo * 100000 / lines100, hi = hhi * 100000 / lines100;
    if (lo < vlo)
        lo = vlo;
    if (hi > vhi)
        hi = vhi;
    if (lo < *min)
        *min = lo;
    if (hi > *max)
        *max = hi;
    return 1;
}

/* the MODES\w,h subkey of the driver key whose width is nearest to w (the
 * first of two): the height does not count */
static struct rkey *nearest_mode(struct rkey *dk, uint32_t w)
{
    struct rkey *mk = reg_open(dk, "MODES", 0), *best = 0;
    uint32_t bestd = ~0u;
    for (struct rkey *k = mk ? mk->child : 0; k; k = k->next) {
        const char *s = k->name;
        uint32_t v = digits(&s), d = v > w ? v - w : w - v;
        if (d < bestd) {
            bestd = d;
            best = k;
        }
    }
    return best;
}

/* RefreshRate: a decimal number and nothing else, or 0 */
static int refresh_rate(const char *s)
{
    if (!s)
        return 0;
    int neg = *s == '-';
    s += neg;
    if (*s < '0' || *s > '9')
        return 0;
    int v = (int)digits(&s);
    return *s ? 0 : neg ? -v : v;
}

void monitor_info(struct monitor_info *o, struct rkey *ek, struct rkey *dk, const char *refresh, uint32_t w, uint32_t h)
{
    static const struct monitor_info none;
    uint32_t min = ~0u, max = 0;
    int have = 0, rr = refresh_rate(refresh);
    *o = none;
    if (rr > 0) {                       /* the user's rate stands for the monitor */
        o->flags = MON_NOT_VALID | MON_MAX_ONLY;
        o->refresh_max = (uint16_t)rr;
        return;
    }
    struct rkey *mode = dk ? nearest_mode(dk, w) : 0;
    char name[12];
    for (uint32_t i = 1; mode && i < 1000; i++) {
        name[0] = 0;
        add(name, sizeof name, "Mode");
        add_num(name, sizeof name, i);
        const char *s = reg_str(mode, name);
        if (!s)
            break;
        have |= ranges(o, s, h, &min, &max);
    }
    if (!have)
        have = ranges(o, reg_str(ek, "MonitorRanges"), h, &min, &max);
    if (rr != -1) {
        *o = none;
        o->flags = MON_NOT_VALID | MON_DISABLED | (have ? 0 : MON_MAX_ONLY);
        return;
    }
    struct rval *ev = reg_value(ek, "EDID");
    const uint8_t *e = ev && ev->len >= EDID_SIZE && monitor_edid_ok(ev->data) ? ev->data : 0;
    struct timing t;
    for (int i = 0; e && i < NTIMINGS; i++)
        if (timing(e, i, &t) && t.w == w && t.h == h) {
            if (t.hz < min)
                min = t.hz;
            if (t.hz > max)
                max = t.hz;
        }
    o->refresh_max = (uint16_t)max;
    if (have)
        o->refresh_min = (uint16_t)(min < max ? min : max);
    else
        o->flags = MON_NOT_VALID | (e ? MON_MAX_ONLY : 0);
}
