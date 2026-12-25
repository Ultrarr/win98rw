/* SPDX-License-Identifier: GPL-2.0-or-later
 * The standard display adapter of a PCI display controller without a
 * driver (see stdvga.h). */
#include "init.h"
#include "stdvga.h"

#define CLASS_DISPLAY "System\\CurrentControlSet\\Services\\Class\\Display"

struct pci_id { uint32_t id, sub, rev, c; };

/* t with the function's numbers in hex: $v vendor, $d device, $s subsystem,
 * $r revision, $h revision in 3 digits, $C class code, $c its first two
 * bytes. Every list below fits. */
static INIT void set_ids(struct rkey *ek, const char *name, const char *t, const struct pci_id *p)
{
    char b[400];
    uint32_t n = 0;
    if (reg_str(ek, name))
        return;
    for (; *t && n < sizeof b - 9; t++) {
        uint32_t v = 0;
        int digits = 0;
        if (*t != '$') {
            b[n++] = *t;
            continue;
        }
        switch (*++t) {
        case 'v': v = p->id; digits = 4; break;
        case 'd': v = p->id >> 16; digits = 4; break;
        case 's': v = p->sub; digits = 8; break;
        case 'r': v = p->rev; digits = 2; break;
        case 'h': v = p->rev; digits = 3; break;
        case 'C': v = p->c; digits = 6; break;
        case 'c': v = p->c >> 8; digits = 4; break;
        }
        while (digits--)
            b[n++] = "0123456789ABCDEF"[v >> (4 * digits) & 15];
    }
    b[n] = 0;
    reg_set_str(ek, name, b);
}

#define DEV "PCI\\VEN_$v&DEV_$d"

INIT void stdvga_ids(struct rkey *ek, uint32_t id, uint32_t sub, uint32_t rev, uint32_t c)
{
    struct pci_id p = { id, sub, rev, c };
    if (!ek)
        return;
    set_ids(ek, "HardwareID", DEV "&SUBSYS_$s&REV_$r," DEV "&SUBSYS_$s," DEV "&REV_$r&CC_$c," DEV "&CC_$C," DEV "&CC_$c", &p);
    set_ids(ek, "CompatibleIDs", DEV "&REV_$r," DEV ",PCI\\VEN_$v&CC_$C,PCI\\VEN_$v&CC_$c,PCI\\VEN_$v,PCI\\CC_$C,PCI\\CC_$c", &p);
    set_ids(ek, "HWRevision", "$h", &p);
}

static INIT struct rkey *class_key(int create)
{
    return reg_open(reg_predef(HKEY_LOCAL_MACHINE), CLASS_DISPLAY, create);
}

/* "Display\NNNN" -> NNNN, or 0 */
static INIT const char *instance(const char *driver)
{
    if (!driver || cfg_strnicmp(driver, "Display\\", 8))
        return 0;
    return driver + 8;
}

INIT int stdvga_is(const char *driver)
{
    const char *n = instance(driver);
    struct rkey *k = n ? reg_open(class_key(0), n, 0) : 0;
    const char *m = reg_str(k, "MatchingDeviceId"), *d = reg_str(k, "DriverDesc");
    /* an INF's install (VBEMP, MSDISP's own VGA) records its INF */
    return m && d && !cfg_stricmp(m, STDVGA_MATCH) && !cfg_stricmp(d, STDVGA_DESC) && !reg_str(k, "InfPath");
}

INIT const char *stdvga_install(struct rkey *ek)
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
static INIT int used(struct rkey *k, const char *driver, int depth)
{
    const char *d = reg_str(k, "Driver");
    if (d && !cfg_stricmp(d, driver))
        return 1;
    for (struct rkey *c = depth ? k->child : 0; c; c = c->next)
        if (used(c, driver, depth - 1))
            return 1;
    return 0;
}

INIT void stdvga_drop(const char *old)
{
    const char *n = instance(old);
    struct rkey *e = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Enum", 0);
    if (!n || !stdvga_is(old) || (e && used(e, old, 3)))
        return;
    struct rkey *k = reg_open(class_key(0), n, 0);
    if (k)
        reg_delete_key(k);
}
