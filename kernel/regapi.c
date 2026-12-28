/* SPDX-License-Identifier: GPL-2.0-or-later
 * The registry for Win32 programs, and its files.
 *
 * Hives: the loader reads SYSTEM.DAT (HKEY_LOCAL_MACHINE) and USER.DAT
 * (HKEY_USERS) from the directory of W98RW.SYS; they are Windows 95/98
 * CREG files (common/creg.c) and go into the registry tree of
 * common/reg.c that the VxD services use (config.c). A SYSTEM.REG text file
 * is only an import: config_load reads it first, the hives go over it.
 *
 * Win32 programs reach the registry through the DPMI host's vendor entry
 * point (INT 2Fh AX=168Ah with "W98RW"), which ADVAPI32.DLL calls with
 *   EAX = function, EBX = flat address of its dword arguments,
 * and gets a Win32 error code back in EAX:
 *   148h..15Eh  the VMM registry service of that number (_RegOpenKey ..
 *               _RegQueryInfoKey), same arguments; pointers are checked
 *   100h  (buf[128], &dirty)  directory of the hives; changed hives
 *               (bit 0 SYSTEM.DAT, bit 1 USER.DAT)
 *   101h  (hive, buf, &len)   CREG image of hive 0 (HKLM) or 1 (HKU);
 *               *len is the buffer size, the size needed on return
 *   102h  (hive)              the hive was saved
 *   103h  ()                  closes all handles of the program
 *   104h  (hive, buf, &len, &version)  image with its change number
 *   105h  (hive, version)     mark only that image as saved
 * The kernel cannot write files once DOS runs on its own, so ADVAPI32
 * saves a changed hive itself (RegFlushKey, and when the program ends).
 * Changes made by VxDs are not saved, as before. */
#include "kernel.h"
#include "bootinfo.h"
#include "vmmint.h"
#include "../common/reg.h"
#include "../common/creg.h"
#include "../common/vendor/registry.h"
#include "settings.h"

static char reg_dir[128];
static u32 version[2];
static u32 dirty;                   /* bit 0 HKLM, bit 1 HKU */

/* The kernel's own path, from the loader; returns the length of its
 * directory part, with the backslash. */
INIT u32 boot_path(char *path, u32 cap)
{
    uptr p = ((uptr)boot.kpath_seg << 4) + boot.kpath_off;
    u32 n = 0, dir = 0;
    if (boot.kpath_seg)
        while (n < cap - 1 && (path[n] = (char)peek8(p + n)) != 0) {
            if (path[n] == '\\' || path[n] == ':')
                dir = n + 1;
            n++;
        }
    path[n] = 0;
    return dir;
}

INIT void registry_boot(void) { reg_dir[boot_path(reg_dir, sizeof reg_dir)] = 0; }

/* The hives go over whatever is in the tree (SYSTEM.REG, which config_load
 * reads as an import), so their values win. registry_hives_early (before
 * the kernel's own drivers start, so they can read their settings) keeps
 * the loader's copies; registry_hives, called by config_load and once more
 * after vmm_init (without VxDs config_load does not run), reads them again
 * over SYSTEM.REG and frees them. */
static INIT void hives(int keep)
{
    static const char *const names[2] = { "SYSTEM.DAT", "USER.DAT" };
    static const u32 roots[2] = { HKEY_LOCAL_MACHINE, HKEY_USERS };
    reg_root();
    for (u32 h = 0; h < 2; h++) {
        u32 size = boot.reg_size[h], phys = boot.reg_phys[h];
        if (!size)
            continue;
        int r = creg_load(reg_predef(roots[h]), P2V(phys), size);
        if (keep)
            continue;
        boot.reg_size[h] = 0;
        kprintf("registry: %s, %u bytes%s\n", names[h], size,
                r == CREG_BAD ? ", damaged (partly read)" : r ? ", out of memory" : "");
        for (u32 i = 0; i < PAGES(size); i++)
            frame_free(phys + i * 4096);
    }
}

INIT void registry_hives_early(void) { hives(1); }
INIT void registry_hives(void) { hives(0); }

/* A win98rw setting (docs/SETTINGS.md): W98RW_name in the DOS environment
 * wins; otherwise the value name of HKLM\Software\win98rw\Settings, a
 * string or a DWORD (as decimal). NULL when neither has it. */
const char *registry_setting(const char *name, char *buf, u32 cap)
{
    struct rkey *k = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Software\\win98rw\\Settings", 0);
    struct rval *v = k ? reg_value(k, name) : NULL;
    if (!v || cap < 12)
        return NULL;
    if (v->type == 4 && v->len == 4) {             /* REG_DWORD */
        u32 x = v->data[0] | v->data[1] << 8 | v->data[2] << 16 | (u32)v->data[3] << 24, n = 0;
        char t[12];
        do t[n++] = (char)('0' + x % 10); while ((x /= 10) && n < sizeof t);
        for (u32 i = 0; i < n; i++)
            buf[i] = t[n - 1 - i];
        buf[n] = 0;
        return buf;
    }
    if (v->type != 1 && v->type != 2)              /* REG_SZ, REG_EXPAND_SZ */
        return NULL;
    u32 n = v->len < cap ? v->len : cap - 1;
    memcpy(buf, v->data, n);
    buf[n] = 0;
    return buf;
}

/* ------------------------------------------------- handles of programs */

/* The VxD services take a key's address as its handle. A program's handles
 * are checked against the keys it was given, so a wrong value cannot make
 * the kernel touch memory that is not a key. */
static u32 *hk;
static u32 nhk, cap_hk;

static int known(u32 h)
{
    if (h >= HKEY_CLASSES_ROOT && h <= HKEY_DYN_DATA && h != 0x80000004u)
        return 1;
    for (u32 i = 0; i < nhk; i++)
        if (hk[i] == h)
            return 1;
    return 0;
}

static void remember(u32 h)
{
    if (nhk == cap_hk) {
        u32 n = cap_hk ? cap_hk * 2 : 32;
        u32 *t = hk ? heap_realloc(hk, n * 4, 0) : heap_alloc(n * 4, 0);
        if (!t)
            return;                 /* the program sees a bad handle later */
        hk = t;
        cap_hk = n;
    }
    hk[nhk++] = h;
}

static void forget(u32 h)
{
    for (u32 i = 0; i < nhk; i++)
        if (hk[i] == h) {
            hk[i] = hk[--nhk];
            return;
        }
}

static struct rkey *key(u32 h)
{
    return h >= HKEY_CLASSES_ROOT && h <= HKEY_DYN_DATA ? reg_predef(h) : (struct rkey *)h;
}

/* deleting k: the program's handles to it and below it go */
static void forget_tree(struct rkey *k)
{
    for (u32 i = 0; i < nhk;) {
        struct rkey *x = (struct rkey *)hk[i];
        while (x && x != k)
            x = x->parent;
        if (x)
            hk[i] = hk[--nhk];
        else
            i++;
    }
}

static void mark(u32 h)
{
    struct rkey *hklm = reg_predef(HKEY_LOCAL_MACHINE), *hku = reg_predef(HKEY_USERS);
    for (struct rkey *k = key(h); k; k = k->parent) {
        if (k == hklm || k == hku) {
            u32 hive = k == hku;
            version[hive]++;
            dirty |= 1u << hive;
            break;
        }
    }
}

void registry_client_gone(void) { nhk = 0; }

/* ---------------------------------------------- the program's memory */

static int umem(u32 p, u32 n) { return p && mm_mapped_range(p, n); }
static int uopt(u32 p, u32 n) { return !p || umem(p, n); }

static int ustr(u32 p)              /* NULL or a string of the program */
{
    if (!p)
        return 1;
    for (u32 i = 0; i < 1024; i++) {
        if (!i || !((p + i) & 0xFFF))
            if (!umem(p + i, 1))
                return 0;
        if (!*(const char *)(p + i))
            return 1;
    }
    return 0;
}

static int ubuf(u32 buf, u32 pcb)   /* buf of *pcb bytes; either may be 0 */
{
    if (!uopt(pcb, 4))
        return 0;
    return !buf || (pcb && uopt(buf, *(u32 *)pcb));
}

#define E_PARAM 87
#define E_BADKEY 1010

/* W98RW_REGTRACE=1: programs' opens, queries and writes in the kernel
 * log, with the key's path, the value's name and what came back */
static void key_path(struct rkey *k, char *b, u32 cap)
{
    struct rkey *ks[12];
    u32 n = 0, o = 0;
    for (; k && k->name && n < 12; k = k->parent)
        ks[n++] = k;
    b[0] = 0;
    while (n--) {
        for (const char *c = ks[n]->name; *c && o + 2 < cap; c++)
            b[o++] = *c;
        if (n && o + 2 < cap)
            b[o++] = '\\';
    }
    b[o] = 0;
}

static void trace_call(u32 fn, const u32 *a, u32 e)
{
    static const char *const nm[] = { "open", "close", "create", "delete", "enum", "query",
                                      "set", "delete value", "enum value", "query", "set" };
    if (fn < VMM_REG_OPEN_KEY || fn > VMM_REG_SET_VALUE_EX || fn == VMM_REG_CLOSE_KEY ||
        fn == VMM_REG_ENUM_KEY || fn == VMM_REG_ENUM_VALUE)
        return;
    char p[160];
    key_path(key(a[0]), p, sizeof p);
    const char *sub = a[1] ? (const char *)a[1] : "";
    if (fn == VMM_REG_QUERY_VALUE_EX) {
        u32 t = a[3] && !e ? *(u32 *)a[3] : 0, n = a[5] && !e ? *(u32 *)a[5] : 0, d = 0;
        if (!e && a[4] && n >= 4)
            d = *(u32 *)a[4];
        kprintf("reg: query %s [%s] -> %u, type %u, %u bytes, %x\n", p, sub, e, t, n, d);
    } else if (fn == VMM_REG_SET_VALUE_EX) {
        kprintf("reg: set %s [%s] type %u, %u bytes, %x -> %u\n", p, sub, a[3], a[5],
                a[4] && a[5] >= 4 ? *(const u32 *)a[4] : 0, e);
    } else {
        kprintf("reg: %s %s \\ %s -> %u\n", nm[fn - VMM_REG_OPEN_KEY], p, sub, e);
    }
}

void registry_vendor_call(struct regs *r)
{
    u32 fn = r->eax, a[12], e = E_PARAM;
    if (!umem(r->ebx, sizeof a)) {
        r->eax = E_PARAM;
        return;
    }
    memcpy(a, (const void *)r->ebx, sizeof a);
    int ok = 1;
    switch (fn) {
    case W98RW_REG_HIVE_INFO:
        if (umem(a[0], sizeof reg_dir) && uopt(a[1], 4)) {
            memcpy((void *)a[0], reg_dir, sizeof reg_dir);
            if (a[1])
                *(u32 *)a[1] = dirty;
            e = 0;
        }
        goto out;
    case W98RW_REG_HIVE_SNAPSHOT:
        if (!a[1] || !umem(a[3], 4))
            goto out;
        /* fall through */
    case W98RW_REG_HIVE_IMAGE: {
        if (a[0] > 1 || !umem(a[2], 4))
            goto out;
        u32 cap = *(u32 *)a[2];
        if (a[1] && !umem(a[1], cap))
            goto out;
        u32 need = creg_save(reg_predef(a[0] ? HKEY_USERS : HKEY_LOCAL_MACHINE), (u8 *)a[1], a[1] ? cap : 0);
        *(u32 *)a[2] = need;
        if (fn == W98RW_REG_HIVE_SNAPSHOT && need && need <= cap)
            *(u32 *)a[3] = version[a[0]];
        e = !need ? 8 : a[1] && need > cap ? 234 : 0;   /* NOT_ENOUGH_MEMORY, MORE_DATA */
        goto out;
    }
    case W98RW_REG_HIVE_COMMIT:
        if (a[0] > 1)
            goto out;
        if (version[a[0]] != a[1]) {
            e = 0;                  /* a later change is still due */
            goto out;
        }
        /* fall through */
    case W98RW_REG_HIVE_SAVED:
        dirty &= ~(1u << (a[0] & 1));
        e = 0;
        goto out;
    case W98RW_REG_CLOSE_ALL:
        nhk = 0;
        e = 0;
        goto out;
    case VMM_REG_OPEN_KEY: case VMM_REG_CREATE_KEY: ok = ustr(a[1]) && umem(a[2], 4); break;
    case VMM_REG_CLOSE_KEY: case VMM_REG_FLUSH_KEY: break;
    case VMM_REG_DELETE_KEY: case VMM_REG_DELETE_VALUE: ok = ustr(a[1]); break;
    case VMM_REG_ENUM_KEY: ok = umem(a[2], a[3] ? a[3] : 1); break;
    case VMM_REG_QUERY_VALUE: ok = ustr(a[1]) && ubuf(a[2], a[3]); break;
    case VMM_REG_SET_VALUE: ok = ustr(a[1]) && ustr(a[3]); break;
    case VMM_REG_ENUM_VALUE: ok = a[2] && ubuf(a[2], a[3]) && uopt(a[5], 4) && ubuf(a[6], a[7]); break;
    case VMM_REG_QUERY_VALUE_EX: ok = ustr(a[1]) && uopt(a[3], 4) && ubuf(a[4], a[5]); break;
    case VMM_REG_SET_VALUE_EX: ok = ustr(a[1]) && (a[4] ? umem(a[4], a[5] ? a[5] : 1) : !a[5]); break;
    case VMM_REG_QUERY_INFO_KEY:
        ok = ubuf(a[1], a[2]) && uopt(a[11], 8);
        for (int i = 4; i < 11; i++)
            ok = ok && uopt(a[i], 4);
        break;
    default:
        e = 1;                      /* ERROR_INVALID_FUNCTION */
        goto out;
    }
    if (!ok)
        goto out;
    if (!known(a[0])) {
        if (fn == VMM_REG_QUERY_VALUE_EX && a[3])
            *(u32 *)a[3] = 0;           /* REG_NONE, as c_query_value_ex */
        e = E_BADKEY;
        goto out;
    }
    if (fn == VMM_REG_DELETE_KEY) {              /* the handles below it go with the key */
        struct rkey *k = reg_open(key(a[0]), (const char *)a[1], 0);
        if (k)
            forget_tree(k);
        mark(a[0]);
    }
    /* a call that changes nothing (RegCreateKey on a key that is there,
     * a value set to what it holds) does not make the hive due for
     * writing: programs do both all the time */
    int same = 0;
    if (fn == VMM_REG_CREATE_KEY) {
        same = reg_open(key(a[0]), (const char *)a[1], 0) != NULL;
    } else if (fn == VMM_REG_SET_VALUE_EX) {
        struct rval *v = reg_value(key(a[0]), a[1] ? (const char *)a[1] : "");
        int sz = a[3] == REG_SZ || a[3] == REG_EXPAND_SZ;
        u32 len = a[5] + (sz && (!a[5] || ((const u8 *)a[4])[a[5] - 1]) ? 1 : 0);
        same = v && v->type == a[3] && v->len == len && a[5] <= len;
        for (u32 i = 0; same && i < a[5]; i++)
            same = v->data[i] == ((const u8 *)a[4])[i];
    }
    e = config_reg_call(fn, a);
    static int tr = -1;
    if (tr < 0)
        tr = vmm_flag("W98RW_REGTRACE");
    if (tr)
        trace_call(fn, a, e);
    if (!e && (fn == VMM_REG_OPEN_KEY || fn == VMM_REG_CREATE_KEY))
        remember(*(u32 *)a[2]);
    if (!e && fn == VMM_REG_CLOSE_KEY)
        forget(a[0]);
    if (!e && !same && (fn == VMM_REG_CREATE_KEY || fn == VMM_REG_SET_VALUE ||
                        fn == VMM_REG_DELETE_VALUE || fn == VMM_REG_SET_VALUE_EX))
        mark(fn == VMM_REG_CREATE_KEY ? *(u32 *)a[2] : a[0]);
out:
    r->eax = e;
}
