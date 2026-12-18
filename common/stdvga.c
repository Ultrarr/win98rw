/* SPDX-License-Identifier: GPL-2.0-or-later
 * The standard display adapter of a PCI display controller without a
 * driver (see stdvga.h). */
#include "stdvga.h"

#define CLASS_DISPLAY "System\\CurrentControlSet\\Services\\Class\\Display"

static char *put(char *o, char *end, const char *s)
{
    while (*s && o < end)
        *o++ = *s++;
    return o;
}

static char *hex(char *o, char *end, uint32_t v, int digits)
{
    for (int i = digits - 1; i >= 0; i--)
        if (o + i < end)
            o[i] = "0123456789ABCDEF"[(v >> (4 * (digits - 1 - i))) & 15];
    return o + digits <= end ? o + digits : end;
}

/* PCI\VEN_vvvv&DEV_dddd */
static char *vendev(char *o, char *end, uint32_t id)
{
    o = put(o, end, "PCI\\VEN_");
    o = hex(o, end, id & 0xFFFF, 4);
    o = put(o, end, "&DEV_");
    return hex(o, end, id >> 16, 4);
}

static char *rev2(char *o, char *end, uint32_t rev)
{
    o = put(o, end, "&REV_");
    return hex(o, end, rev & 0xFF, 2);
}

static char *cc(char *o, char *end, uint32_t c, int full)
{
    o = put(o, end, "CC_");
    return full ? hex(o, end, c & 0xFFFFFF, 6) : hex(o, end, (c >> 8) & 0xFFFF, 4);
}

void stdvga_ids(struct rkey *ek, uint32_t id, uint32_t sub, uint32_t rev, uint32_t c)
{
    char b[400], *o, *end = b + sizeof b - 1;
    if (!ek)
        return;
    if (!reg_str(ek, "HardwareID")) {
        o = vendev(b, end, id);
        o = put(o, end, "&SUBSYS_");
        o = hex(o, end, sub, 8);
        o = rev2(o, end, rev);
        o = put(o, end, ",");
        o = vendev(o, end, id);
        o = put(o, end, "&SUBSYS_");
        o = hex(o, end, sub, 8);
        o = put(o, end, ",");
        o = vendev(o, end, id);
        o = rev2(o, end, rev);
        o = put(o, end, "&");
        o = cc(o, end, c, 0);
        o = put(o, end, ",");
        o = vendev(o, end, id);
        o = put(o, end, "&");
        o = cc(o, end, c, 1);
        o = put(o, end, ",");
        o = vendev(o, end, id);
        o = put(o, end, "&");
        o = cc(o, end, c, 0);
        *o = 0;
        reg_set_str(ek, "HardwareID", b);
    }
    if (!reg_str(ek, "CompatibleIDs")) {
        o = vendev(b, end, id);
        o = rev2(o, end, rev);
        o = put(o, end, ",");
        o = vendev(o, end, id);
        for (int full = 1; full >= 0; full--) {
            o = put(o, end, ",PCI\\VEN_");
            o = hex(o, end, id & 0xFFFF, 4);
            o = put(o, end, "&");
            o = cc(o, end, c, full);
        }
        o = put(o, end, ",PCI\\VEN_");
        o = hex(o, end, id & 0xFFFF, 4);
        for (int full = 1; full >= 0; full--) {
            o = put(o, end, ",PCI\\");
            o = cc(o, end, c, full);
        }
        *o = 0;
        reg_set_str(ek, "CompatibleIDs", b);
    }
    if (!reg_str(ek, "HWRevision")) {
        o = hex(b, end, rev & 0xFFF, 3);
        *o = 0;
        reg_set_str(ek, "HWRevision", b);
    }
}

static struct rkey *class_key(int create)
{
    return reg_open(reg_predef(HKEY_LOCAL_MACHINE), CLASS_DISPLAY, create);
}

/* "Display\NNNN" -> NNNN, or 0 */
static const char *instance(const char *driver)
{
    if (!driver || cfg_strnicmp(driver, "Display\\", 8))
        return 0;
    return driver + 8;
}

int stdvga_is(const char *driver)
{
    const char *n = instance(driver);
    struct rkey *k = n ? reg_open(class_key(0), n, 0) : 0;
    const char *m = reg_str(k, "MatchingDeviceId"), *d = reg_str(k, "DriverDesc");
    /* an INF's install (VBEMP, MSDISP's own VGA) records its INF */
    return m && d && !cfg_stricmp(m, STDVGA_MATCH) && !cfg_stricmp(d, STDVGA_DESC) && !reg_str(k, "InfPath");
}

const char *stdvga_install(struct rkey *ek)
{
    struct rkey *ck = class_key(1);
    if (!ek || !ck)
        return 0;
    if (!reg_str(ck, ""))
        reg_set_str(ck, "", "Display adapters");
    if (!reg_str(ck, "Link"))
        reg_set_str(ck, "Link", "{4d36e968-e325-11ce-bfc1-08002be10318}");
    char nn[5] = "0000", drv[16] = "Display\\";
    for (uint32_t n = 0; n < 10000; n++) {
        nn[0] = (char)('0' + n / 1000);
        nn[1] = (char)('0' + n / 100 % 10);
        nn[2] = (char)('0' + n / 10 % 10);
        nn[3] = (char)('0' + n % 10);
        if (!reg_open(ck, nn, 0))
            break;
    }
    struct rkey *k = reg_open(ck, nn, 1);
    if (!k)
        return 0;
    reg_set_str(k, "DevLoader", "*vdd");
    reg_set_str(k, "DriverDesc", STDVGA_DESC);
    reg_set_str(k, "MatchingDeviceId", STDVGA_MATCH);
    reg_set_str(k, "Ver", "4.0");
    for (int i = 0; i < 4; i++)
        drv[8 + i] = nn[i];
    drv[12] = 0;
    reg_set_str(ek, "Class", "Display");
    reg_set_str(ek, "ClassGUID", "{4d36e968-e325-11ce-bfc1-08002be10318}");
    reg_set_str(ek, "DeviceDesc", STDVGA_DESC);
    reg_set_str(ek, "Mfg", "(Standard display types)");
    reg_set_str(ek, "Driver", drv);
    return reg_str(ek, "Driver");
}

/* is driver (a Display\NNNN name) the Driver= of a hardware key below k? */
static int used(struct rkey *k, const char *driver, int depth)
{
    const char *d = reg_str(k, "Driver");
    if (d && !cfg_stricmp(d, driver))
        return 1;
    for (struct rkey *c = depth ? k->child : 0; c; c = c->next)
        if (used(c, driver, depth - 1))
            return 1;
    return 0;
}

void stdvga_drop(const char *old)
{
    const char *n = instance(old);
    struct rkey *e = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Enum", 0);
    if (!n || !stdvga_is(old) || (e && used(e, old, 3)))
        return;
    struct rkey *k = reg_open(class_key(0), n, 0);
    if (k)
        reg_delete_key(k);
}
