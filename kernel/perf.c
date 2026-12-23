/* SPDX-License-Identifier: GPL-2.0-or-later
 * PERF (48h): performance counters. A VxD registers itself as a server and
 * its counters one by one; System Monitor finds their names in the
 * registry (HKLM\System\CurrentControlSet\Control\PerfStats\Enum) and
 * reads their values as the binary values "server\counter" of
 * HKEY_DYN_DATA\PerfStats\StatData. Reading the same value of StartStat
 * and StopStat tells the server that somebody looks and has stopped
 * looking. Specification: docs/cleanroom/vxd-services.md, section 25. */
#include "vmmint.h"
#include "../common/reg.h"
#pragma GCC optimize("Os")

#define ENUM_KEY "System\\CurrentControlSet\\Control\\PerfStats\\Enum"

#define PSTF_FUNCPTR 0x001u
#define PSTF_RATE 0x002u
#define PSTF_FACTOR_MULTIPLY 0x040u
#define PSTF_FACTOR_DIVIDE 0x080u
#define PSTF_COMPLEX 0x100u

#define PMSG_START_STAT 0x11u
#define PMSG_STOP_STAT 0x12u

struct perf_server_0 { u32 level, flags; const char *name, *node; u32 control; };
struct perf_stat_0 { u32 level, flags; const char *name, *node, *reserved, *desc; u32 func, factor; };

#define NODE_MAX 64
struct server { struct server *next; u32 control; char node[NODE_MAX]; };
struct stat {
    struct stat *next;
    struct server *srv;
    u32 flags, func, factor;
    char path[2 * NODE_MAX];        /* server\counter */
};
static struct server *servers;
static struct stat *stats;
static struct rkey *dyn[3];             /* StatData, StartStat, StopStat */

static struct server *server_of(u32 h)
{
    for (struct server *s = servers; s; s = s->next)
        if ((u32)s == h)
            return s;
    return NULL;
}

static struct stat *stat_of(u32 h)
{
    for (struct stat *s = stats; s; s = s->next)
        if ((u32)s == h)
            return s;
    return NULL;
}

static int copy(char *d, u32 cap, const char *s)    /* 0: too long */
{
    u32 n = 0;
    while (s[n] && n + 1 < cap) {
        d[n] = s[n];
        n++;
    }
    d[n] = 0;
    return !s[n];
}

static struct rkey *enum_key(const char *path, int create)
{
    struct rkey *k = reg_open(reg_predef(HKEY_LOCAL_MACHINE), ENUM_KEY, create);
    return k ? reg_open(k, path, create) : NULL;
}

static void drop_key(const char *path)
{
    struct rkey *k = enum_key(path, 0);
    if (k)
        reg_delete_key(k);
}

static u32 server_register(const struct perf_server_0 *p)
{
    struct server *s;
    if (!p || !p->node || !*p->node || !(s = heap_alloc(sizeof *s, 1)))
        return 0;
    if (!copy(s->node, sizeof s->node, p->node)) {
        heap_free(s);
        return 0;
    }
    s->control = p->control;
    s->next = servers;
    servers = s;
    if (p->name)
        reg_set_str(enum_key(s->node, 1), "Name", p->name);
    kprintf("perf: server %s\n", s->node);
    return (u32)s;
}

static u32 add_stat(u32 h, const struct perf_stat_0 *p)
{
    static const char *const names[3] = { "PerfStats\\StatData", "PerfStats\\StartStat", "PerfStats\\StopStat" };
    static const u32 zero;
    struct server *srv = server_of(h);
    struct stat *s;
    if (!p || !p->node || !*p->node || !(s = heap_alloc(sizeof *s, 1)))
        return 0;
    /* a counter without a server is accepted, as on Windows 98 SE, and
     * nobody can find it */
    s->srv = srv;
    s->flags = p->flags;
    s->func = p->func;
    s->factor = p->factor;
    if (srv) {
        u32 n = strlen(srv->node);
        memcpy(s->path, srv->node, n);
        s->path[n] = '\\';
        if (!copy(s->path + n + 1, NODE_MAX, p->node)) {
            heap_free(s);
            return 0;
        }
        struct rkey *k = enum_key(s->path, 1);
        if (p->name)
            reg_set_str(k, "Name", p->name);
        if (p->desc)
            reg_set_str(k, "Description", p->desc);
        reg_set_str(k, "Differentiate", p->flags & PSTF_RATE ? "TRUE" : "FALSE");
        for (u32 i = 0; i < 3; i++) {
            if (!dyn[i])
                dyn[i] = reg_open(reg_predef(HKEY_DYN_DATA), names[i], 1);
            if (dyn[i])
                reg_set(dyn[i], s->path, REG_BINARY, &zero, sizeof zero);
        }
    }
    s->next = stats;
    stats = s;
    return (u32)s;
}

static void remove_stat(u32 h)
{
    struct stat *s = stat_of(h), **p = &stats;
    if (!s)
        return;
    while (*p != s)
        p = &(*p)->next;
    *p = s->next;
    if (s->srv) {
        drop_key(s->path);
        for (u32 i = 0; i < 3; i++)
            reg_delete_value(dyn[i], s->path);
    }
    heap_free(s);
}

static void server_deregister(u32 h)
{
    struct server *s = server_of(h), **p = &servers;
    if (!s)
        return;
    for (struct stat *t = stats, *n; t; t = n) {
        n = t->next;
        if (t->srv == s)
            remove_stat((u32)t);
    }
    while (*p != s)
        p = &(*p)->next;
    *p = s->next;
    drop_key(s->node);
    heap_free(s);
}

static u32 value(const struct stat *s, int depth)
{
    u32 v = 0;
    if (s->flags & PSTF_COMPLEX) {      /* the sum of others: a list of handles, 0 ends it */
        const u32 *l = (const u32 *)s->func;
        for (; l && *l && depth < 4; l++) {
            const struct stat *t = stat_of(*l);
            if (t)
                v += value(t, depth + 1);
        }
    } else if (s->func) {
        v = s->flags & PSTF_FUNCPTR ? vmm_ccall5(s->func, (u32)s, 0, 0, 0, 0) : *(const volatile u32 *)s->func;
    }
    if (s->flags & PSTF_FACTOR_MULTIPLY)
        v *= s->factor;
    else if ((s->flags & PSTF_FACTOR_DIVIDE) && s->factor)
        v /= s->factor;
    return v;
}

/* a value of key k is about to be read (config.c) */
void perf_query(struct rkey *k, const char *name)
{
    u32 i = 0;
    while (i < 3 && dyn[i] != k)
        i++;
    if (!k || i == 3 || !name)
        return;
    for (struct stat *s = stats; s; s = s->next) {
        if (!s->srv || cfg_stricmp(s->path, name))
            continue;
        if (i && s->srv->control)
            vmm_ccall5(s->srv->control, i == 1 ? PMSG_START_STAT : PMSG_STOP_STAT, (u32)s, 0, 0, 0);
        u32 v = value(s, 0);
        reg_set(k, s->path, REG_BINARY, &v, sizeof v);
        return;
    }
}

static void perf_version(struct sregs *f)
{
    f->eax = 0x400;
    f->eflags &= ~EFL_CF;
}

struct ddb perf_ddb = { .req_device = 0x48, .name = "PERF    " };

void perf_services(void)
{
    static u32 perf_tab[5];
    static const struct builtin_svc perf[] = { { 0, perf_version } };
    vmm_builtin(&perf_ddb, perf_tab, 5, perf, 1);
    perf_tab[1] = (u32)server_register;
    perf_tab[2] = (u32)server_deregister;
    perf_tab[3] = (u32)add_stat;
    perf_tab[4] = (u32)remove_stat;
}
