/* SPDX-License-Identifier: GPL-2.0-or-later
 * Configuration for VxDs: SYSTEM.INI (the Get_Profile_* services) and the
 * registry (_RegOpenKey and friends), both read at boot from the Windows
 * directory (the directory of W98RW.SYS). The registry itself is
 * SYSTEM.DAT/USER.DAT (regapi.c); a SYSTEM.REG (REGEDIT4) found there is
 * read first, as an import, and the hives go over it. It is kept in the
 * kernel heap and shared with Win32 programs through ADVAPI32, which
 * writes the changed hives back. */
#include "kernel.h"
#include "vmmint.h"
#include "../common/reg.h"
#include "../common/ini.h"
#include "../common/vendor/registry.h"

void *cfg_alloc(uint32_t n) { return heap_alloc(n ? n : 1, 0); }
void cfg_free(void *p) { if (p) heap_free(p); }

static char *ini;                   /* SYSTEM.INI, prepared (NUL-separated lines) */
static u32 ini_len;

INIT void config_load(const char *dir)
{
    char path[160];
    u32 n = str_add(path, 0, sizeof path - 15, dir), len;
    const char *names[2] = { "SYSTEM.INI", "SYSTEM.REG" };
    for (u32 f = 0; f < 2; f++) {
        str_add(path, n, sizeof path, names[f]);
        u32 phys = vmm_read_file(path, &len);
        if (!phys) {
            kprintf("config: %s not found\n", path);
            continue;
        }
        char *text = P2V(phys);
        if (f == 0) {
            ini = heap_alloc(len + 1, 0);
            if (ini) {
                memcpy(ini, text, len);
                ini[len] = 0;
                ini_prepare(ini, len);
                ini_len = len;
            }
        } else {
            u32 bad = reg_load(text, len);
            if (bad)
                kprintf("config: %u line(s) of %s not understood\n", bad, path);
        }
        frame_free_contig(phys, PAGES(len));
        kprintf("config: %s, %u bytes\n", path, len);
    }
    reg_root();
    registry_hives();               /* the hives win over SYSTEM.REG */
}

/* ------------------------------------------------------- SYSTEM.INI */

const char *config_profile(const char *sec, const char *key, const char *after)
{
    return ini ? ini_get(ini, ini_len, sec ? sec : "386Enh", key, after) : NULL;
}

/* ESI = section (0: [386Enh]), EDI = key. Not there: CF and ZF set, the
 * default kept; there but not usable: CF set, ZF clear. */
static const char *lookup(struct sregs *f)
{
    const char *v = f->edi ? config_profile((const char *)f->esi, (const char *)f->edi, NULL) : NULL;
    if (!v)
        f->eflags |= EFL_CF | EFL_ZF;
    return v;
}

static int number(const char *s, u32 base, u32 *out, u32 places)
{
    int neg = *s == '-';
    if (neg || *s == '+')
        s++;
    u32 v = 0, any = 0, frac = 0, in_frac = 0;
    for (;; s++) {
        u32 d;
        if (*s == '.' && places && !in_frac) {
            in_frac = 1;
            continue;
        }
        if ((d = hex_digit(*s)) >= base)
            break;
        if (in_frac) {
            if (frac < places) {
                v = v * 10 + d;
                frac++;
            }
        } else
            v = v * base + d;
        any = 1;
    }
    if (!any || (*s && *s != ' ' && *s != '\t' && *s != ';' && !(base == 16 && (*s | 0x20) == 'h')))
        return 0;
    for (; frac < places; frac++)
        v *= 10;
    *out = neg ? (u32)-(int)v : v;
    return 1;
}

static void p_int(struct sregs *f, u32 base, u32 places)
{
    const char *v = lookup(f);
    u32 x;
    if (!v)
        return;
    if (number(v, base, &x, places)) {
        f->eax = x;
        f->eflags &= ~(EFL_CF | EFL_ZF);
    } else {
        f->eflags |= EFL_CF;
        f->eflags &= ~EFL_ZF;
    }
}

static void s_decimal(struct sregs *f) { p_int(f, 10, 0); }
static void s_hex(struct sregs *f) { p_int(f, 16, 0); }
static void s_fixed(struct sregs *f) { p_int(f, 10, f->ecx); }   /* ECX decimal places */

static int word(const char *v, const char *w)
{
    while (*w && (*v | 0x20) == *w)
        v++, w++;
    return !*w && (!*v || *v == ' ' || *v == '\t' || *v == ';');
}

int config_boolean(const char *v)
{
    static const char *const yes[] = { "1", "yes", "on", "true" }, *const no[] = { "0", "no", "off", "false" };
    for (u32 i = 0; i < 4; i++)
        if (word(v, yes[i]) || word(v, no[i]))
            return word(v, yes[i]);
    return -1;
}

static void s_boolean(struct sregs *f)
{
    const char *v = lookup(f);
    if (!v)
        return;
    int on = config_boolean(v);
    if (on >= 0) {
        f->eax = on ? 0xFFFFFFFFu : 0;
        f->eflags &= ~(EFL_CF | EFL_ZF);
        return;
    }
    f->eflags |= EFL_CF;
    f->eflags &= ~EFL_ZF;
}

/* Get_Profile_String: EDX = the string, or the default kept with CF set */
static void s_string(struct sregs *f)
{
    const char *v = lookup(f);
    if (!v)
        return;
    f->edx = (u32)v;
    f->eflags &= ~(EFL_CF | EFL_ZF);
}

/* Get_Next_Profile_String: EDX = the previous string, EDI = key */
static void s_next_string(struct sregs *f)
{
    const char *v = ini && f->edi ? ini_next(ini, ini_len, (const char *)f->edi, (const char *)f->edx) : NULL;
    if (!v) {
        f->eflags |= EFL_CF | EFL_ZF;
        return;
    }
    f->edx = (u32)v;
    f->eflags &= ~(EFL_CF | EFL_ZF);
}

/* --------------------------------------------------------- registry */

#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_BADKEY 1010
#define ERROR_MORE_DATA 234
#define ERROR_OUTOFMEMORY 14
#define ERROR_NO_MORE_ITEMS 259

/* A key handle is a predefined HKEY or the address of the key. */
static struct rkey *key_of(u32 h)
{
    if (h >= HKEY_CLASSES_ROOT && h <= HKEY_DYN_DATA)
        return reg_predef(h);
    return h >= 0xC0000000u ? (struct rkey *)h : NULL;
}

static u32 c_open(u32 h, const char *sub, u32 *res)
{
    struct rkey *k = reg_open(key_of(h), sub, 0);
    if (res)
        *res = k ? (u32)k : 0;
    return k ? ERROR_SUCCESS : key_of(h) ? ERROR_FILE_NOT_FOUND : ERROR_BADKEY;
}

static u32 c_create(u32 h, const char *sub, u32 *res)
{
    struct rkey *k = reg_path_ok(sub) ? reg_open(key_of(h), sub, 1) : NULL;
    if (res)
        *res = k ? (u32)k : 0;
    if (!reg_path_ok(sub))
        return 87;                  /* ERROR_INVALID_PARAMETER: a name over 255 characters */
    return k ? ERROR_SUCCESS : key_of(h) ? ERROR_OUTOFMEMORY : ERROR_BADKEY;
}

/* _GetRegistryKey(type, name, flags, &hkey): a device's key by type,
 * REGTYPE_ENUM (0) under HKLM\Enum, REGTYPE_CLASS (1) under
 * ...\Services\Class, REGTYPE_VXD (2) under ...\Services\VxD;
 * REGKEY_CREATE_IFNOTEXIST (1) in flags creates it. */
static u32 c_get_registry_key(u32 type, const char *name, u32 flags, u32 *res)
{
    static const char *const base[3] = {
        "Enum", "System\\CurrentControlSet\\Services\\Class", "System\\CurrentControlSet\\Services\\VxD",
    };
    if (res)
        *res = 0;
    if (type > 2 || !name)
        return ERROR_BADKEY;
    struct rkey *k = reg_open(reg_open(reg_predef(HKEY_LOCAL_MACHINE), base[type], flags & 1), name, flags & 1);
    if (res && k)
        *res = (u32)k;
    return k ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
}

static u32 c_close(u32 h) { (void)h; return ERROR_SUCCESS; }
static u32 c_flush(u32 h) { (void)h; return ERROR_SUCCESS; }

static u32 c_delete_key(u32 h, const char *sub)
{
    struct rkey *k = reg_open(key_of(h), sub, 0);
    return k && reg_delete_key(k) == 0 ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
}

static u32 put_str(const char *s, char *buf, u32 cap)
{
    u32 n = cfg_strlen(s);
    if (n + 1 > cap)
        return ERROR_MORE_DATA;
    memcpy(buf, s, n + 1);
    return ERROR_SUCCESS;
}

static u32 c_enum_key(u32 h, u32 i, char *buf, u32 cap)
{
    struct rkey *k = reg_subkey(key_of(h), i);
    return k ? put_str(k->name, buf, cap) : ERROR_NO_MORE_ITEMS;
}

/* data out: size in *len always, the bytes when they fit */
static u32 put_data(const struct rval *v, u32 *type, void *data, u32 *len)
{
    if (type)
        *type = v->type;
    if (!len)
        return data ? ERROR_MORE_DATA : ERROR_SUCCESS;
    u32 cap = *len;
    *len = v->len;
    if (!data)
        return ERROR_SUCCESS;
    if (v->len > cap)
        return ERROR_MORE_DATA;
    memcpy(data, v->data, v->len);
    return ERROR_SUCCESS;
}

static u32 c_query_value(u32 h, const char *sub, char *data, u32 *len)
{
    struct rkey *k = reg_open(key_of(h), sub, 0);
    if (!k)
        return ERROR_FILE_NOT_FOUND;
    struct rval *v = reg_value(k, "");
    if (!v) {                       /* the default value of a key: "" */
        static const struct rval empty = { 0, (char *)"", REG_SZ, 1, (u8 *)"" };
        v = (struct rval *)&empty;
    }
    return put_data(v, NULL, data, len);
}

static u32 c_set_value(u32 h, const char *sub, u32 type, const char *data, u32 len)
{
    (void)len;
    if (!reg_path_ok(sub))
        return 87;                      /* ERROR_INVALID_PARAMETER */
    struct rkey *k = reg_open(key_of(h), sub, 1);
    if (!k || type != REG_SZ || !data)
        return k ? 87 : ERROR_BADKEY;
    int e = reg_set_str(k, "", data);
    return e == -2 ? 87 : e ? ERROR_OUTOFMEMORY : ERROR_SUCCESS;
}

static u32 c_delete_value(u32 h, const char *name)
{
    return reg_delete_value(key_of(h), name) == 0 ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
}

static u32 c_enum_value(u32 h, u32 i, char *name, u32 *namelen, u32 *res, u32 *type, void *data, u32 *len)
{
    (void)res;
    struct rval *v = reg_value_at(key_of(h), i);
    if (!v)
        return ERROR_NO_MORE_ITEMS;
    u32 n = cfg_strlen(v->name);
    if (!namelen || n + 1 > *namelen)
        return ERROR_MORE_DATA;
    memcpy(name, v->name, n + 1);
    *namelen = n;
    return put_data(v, type, data, len);
}

/* As on Windows 98 SE, a failure other than a short buffer clears the type
 * (ATI's Direct3D driver goes by it alone), and a default value that was
 * never set is an empty string, whatever the size of the buffer. */
static u32 c_query_value_ex(u32 h, const char *name, u32 *res, u32 *type, void *data, u32 *len)
{
    (void)res;
    if (type)
        *type = 0;                      /* REG_NONE */
    struct rkey *k = key_of(h);
    if (!k)
        return ERROR_BADKEY;
    perf_query(k, name);                /* a performance counter is read now */
    struct rval *v = reg_value(k, name);
    if (!v && name && name[0])
        return ERROR_FILE_NOT_FOUND;
    if (!v) {
        if (type)
            *type = REG_SZ;
        if (data && len && *len)
            *(char *)data = 0;
        if (len)
            *len = 1;
        return ERROR_SUCCESS;
    }
    /* Config Manager's dynamic device keys leave the capacity alone
     * on a short read. A size query still returns the full length. */
    if (data && len && *len < v->len && k->parent &&
        k->parent == reg_open(reg_predef(HKEY_DYN_DATA), "Config Manager\\Enum", 0)) {
        if (type)
            *type = v->type;
        return ERROR_MORE_DATA;
    }
    return put_data(v, type, data, len);
}

static u32 c_set_value_ex(u32 h, const char *name, u32 res, u32 type, const void *data, u32 len)
{
    (void)res;
    struct rkey *k = key_of(h);
    if (!k)
        return ERROR_BADKEY;
    /* a name or data the hive file cannot hold: ERROR_INVALID_PARAMETER */
    int e = reg_set(k, name, type, data, len);
    return e == -2 ? 87 : e ? ERROR_OUTOFMEMORY : ERROR_SUCCESS;
}

static u32 c_query_info(u32 h, char *cls, u32 *clslen, u32 *res, u32 *nsub, u32 *maxsub, u32 *maxcls,
                        u32 *nval, u32 *maxname, u32 *maxdata, u32 *secdesc, u32 *ftime)
{
    (void)res;
    struct rkey *k = key_of(h);
    if (!k)
        return ERROR_BADKEY;
    u32 ns = 0, ms = 0, nv = 0, mn = 0, md = 0;
    for (struct rkey *c = k->child; c; c = c->next, ns++)
        if (cfg_strlen(c->name) > ms) ms = cfg_strlen(c->name);
    for (struct rval *v = k->vals; v; v = v->next, nv++) {
        if (cfg_strlen(v->name) > mn) mn = cfg_strlen(v->name);
        if (v->len > md) md = v->len;
    }
    if (cls && clslen && *clslen) cls[0] = 0;
    if (clslen) *clslen = 0;
    if (nsub) *nsub = ns;
    if (maxsub) *maxsub = ms;
    if (maxcls) *maxcls = 0;
    if (nval) *nval = nv;
    if (maxname) *maxname = mn;
    if (maxdata) *maxdata = md;
    if (secdesc) *secdesc = 0;
    if (ftime) ftime[0] = ftime[1] = 0;
    return ERROR_SUCCESS;
}

/* _RegCreateDynKey: dynamic keys (HKEY_DYN_DATA) as plain keys */
static u32 c_create_dyn(u32 h, const char *sub, u32 a, u32 b, u32 c, u32 *res)
{
    (void)a; (void)b; (void)c;
    return c_create(h ? h : HKEY_DYN_DATA, sub, res);
}

/* A registry service by its VMM number with its arguments, for Win32
 * programs (regapi.c checks their pointers first). */
u32 config_reg_call(u32 n, const u32 *a)
{
    switch (n) {
    case VMM_REG_OPEN_KEY: return c_open(a[0], (const char *)a[1], (u32 *)a[2]);
    case VMM_REG_CLOSE_KEY: return c_close(a[0]);
    case VMM_REG_CREATE_KEY: return c_create(a[0], (const char *)a[1], (u32 *)a[2]);
    case VMM_REG_DELETE_KEY: return c_delete_key(a[0], (const char *)a[1]);
    case VMM_REG_ENUM_KEY: return c_enum_key(a[0], a[1], (char *)a[2], a[3]);
    case VMM_REG_QUERY_VALUE: return c_query_value(a[0], (const char *)a[1], (char *)a[2], (u32 *)a[3]);
    case VMM_REG_SET_VALUE: return c_set_value(a[0], (const char *)a[1], a[2], (const char *)a[3], a[4]);
    case VMM_REG_DELETE_VALUE: return c_delete_value(a[0], (const char *)a[1]);
    case VMM_REG_ENUM_VALUE:
        return c_enum_value(a[0], a[1], (char *)a[2], (u32 *)a[3], 0, (u32 *)a[5], (void *)a[6], (u32 *)a[7]);
    case VMM_REG_QUERY_VALUE_EX:
        return c_query_value_ex(a[0], (const char *)a[1], 0, (u32 *)a[3], (void *)a[4], (u32 *)a[5]);
    case VMM_REG_SET_VALUE_EX:
        return c_set_value_ex(a[0], (const char *)a[1], 0, a[3], (const void *)a[4], a[5]);
    case VMM_REG_FLUSH_KEY: return c_flush(a[0]);
    case VMM_REG_QUERY_INFO_KEY:
        return c_query_info(a[0], (char *)a[1], (u32 *)a[2], 0, (u32 *)a[4],
                            (u32 *)a[5], (u32 *)a[6], (u32 *)a[7], (u32 *)a[8], (u32 *)a[9], (u32 *)a[10], (u32 *)a[11]);
    }
    return 1;                       /* ERROR_INVALID_FUNCTION */
}

INIT void config_services(void (*creg)(u32, const void *), void (*reg)(u32, void (*)(struct sregs *)))
{
    reg(0xAB, s_decimal);           /* Get_Profile_Decimal_Int */
    reg(0xAD, s_fixed);             /* Get_Profile_Fixed_Point */
    reg(0xAF, s_hex);               /* Get_Profile_Hex_Int */
    reg(0xB1, s_boolean);           /* Get_Profile_Boolean */
    reg(0xB3, s_string);            /* Get_Profile_String */
    reg(0xB4, s_next_string);       /* Get_Next_Profile_String */
    creg(VMM_REG_OPEN_KEY, c_open);   /* _RegOpenKey */
    creg(VMM_REG_CLOSE_KEY, c_close);
    creg(VMM_REG_CREATE_KEY, c_create);
    creg(VMM_REG_DELETE_KEY, c_delete_key);
    creg(VMM_REG_ENUM_KEY, c_enum_key);
    creg(VMM_REG_QUERY_VALUE, c_query_value);
    creg(VMM_REG_SET_VALUE, c_set_value);
    creg(VMM_REG_DELETE_VALUE, c_delete_value);
    creg(VMM_REG_ENUM_VALUE, c_enum_value);
    creg(VMM_REG_QUERY_VALUE_EX, c_query_value_ex);
    creg(VMM_REG_SET_VALUE_EX, c_set_value_ex);
    creg(VMM_REG_FLUSH_KEY, c_flush);
    creg(VMM_REG_QUERY_INFO_KEY, c_query_info);
    creg(0x176, c_create_dyn);
    creg(0x16F, c_get_registry_key);
}

/* ----------------------------------------------- device registry keys */

/* The hardware key (HKLM\Enum\<device id>) or, with software, the driver
 * key (HKLM\...\Services\Class\<Driver= of the hardware key>) of a device
 * node, then sub under it. 0 if missing and not created. */
struct rkey *config_dev_key(const char *devid, int software, const char *sub, int create)
{
    struct rkey *k = reg_open(reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Enum", create), devid, create);
    if (software) {
        const char *drv = reg_str(k, "Driver");
        if (!drv)
            return NULL;
        k = reg_open(reg_open(reg_predef(HKEY_LOCAL_MACHINE), "System\\CurrentControlSet\\Services\\Class", create),
                     drv, create);
    }
    return reg_open(k, sub, create);
}
