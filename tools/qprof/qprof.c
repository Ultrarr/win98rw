/* qprof: a QEMU TCG plugin that counts the guest instructions executed at
 * each address, split into phases the guest marks itself. Used by
 * scripts/qprof.sh to see where win98rw spends its time in the
 * benchmarks (docs/BENCH.md, "Profiling").
 *
 * Phase marker: the 5-byte instruction MOV EAX, 4D5250xxh (B8 xx 50 52 4D)
 * starts phase xx (1-63), 00 stops counting. W32PROBE marks its
 * benchmarks this way (tools/w32probe/w32probe.c, PHASE).
 *
 * Option phase=N counts phase N from the start, for a guest that marks
 * nothing (a program of someone else's, profiled as a whole).
 *
 * Output (out=FILE): "phase address instructions block-length" per
 * translated block, and "T phase instructions hlts ints" per phase.
 * Under -icount the counts are exact and the same on every run.
 *
 * Build: cc -O2 -shared -fPIC -I<dir of qemu-plugin.h> $(pkg-config
 * --cflags glib-2.0) -o qprof.so qprof.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

#define NPH 64
struct tbi { uint64_t pc; uint32_t n; uint64_t cnt[NPH]; };
static GHashTable *tbs;
static unsigned phase;
static uint64_t hlts[NPH], ints[NPH], tot[NPH];
static FILE *out;

static void tb_exec(unsigned int cpu, void *u)
{
    struct tbi *t = u;
    (void)cpu;
    if (phase) {
        t->cnt[phase] += t->n;
        tot[phase] += t->n;
    }
}

/* 1-31 start a phase, 0 stops. 41h-5Fh start sub-phase 33-63 only while a
 * phase is counting (for code other processes run meanwhile, like the
 * shell's painting) and 40h returns to the phase it interrupted. */
static unsigned outer;
static void set_phase(unsigned int cpu, void *u)
{
    unsigned v = (unsigned)(uintptr_t)u;
    (void)cpu;
    if (v < 0x40) {
        phase = v % 32;
        outer = 0;
    } else if (v == 0x40) {
        if (outer) {
            phase = outer;
            outer = 0;
        }
    } else if (phase) {
        if (!outer)
            outer = phase;
        phase = 32 + (v & 31);
    }
}
static void on_hlt(unsigned int cpu, void *u) { (void)cpu; (void)u; if (phase) hlts[phase]++; }
static void on_int(unsigned int cpu, void *u) { (void)cpu; (void)u; if (phase) ints[phase]++; }

static size_t insn_bytes(struct qemu_plugin_insn *insn, unsigned char *b, size_t len)
{
#if QEMU_PLUGIN_VERSION >= 2
    return qemu_plugin_insn_data(insn, b, len);
#else
    size_t n = qemu_plugin_insn_size(insn);
    if (n > len)
        n = len;
    memcpy(b, qemu_plugin_insn_data(insn), n);
    return qemu_plugin_insn_size(insn);
#endif
}

static void translate(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
    (void)id;
    uint64_t pc = qemu_plugin_tb_vaddr(tb);
    size_t n = qemu_plugin_tb_n_insns(tb);
    uint64_t key = pc ^ ((uint64_t)n << 48);
    struct tbi *t = g_hash_table_lookup(tbs, &key);
    if (!t) {
        t = g_new0(struct tbi, 1);
        t->pc = pc;
        t->n = (uint32_t)n;
        uint64_t *k = g_new(uint64_t, 1);
        *k = key;
        g_hash_table_insert(tbs, k, t);
    }
    qemu_plugin_register_vcpu_tb_exec_cb(tb, tb_exec, QEMU_PLUGIN_CB_NO_REGS, t);
    for (size_t i = 0; i < n; i++) {
        struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
        unsigned char b[16];
        size_t sz = insn_bytes(insn, b, sizeof b);
        if (sz == 5 && b[0] == 0xB8 && b[2] == 0x50 && b[3] == 0x52 && b[4] == 0x4D)
            qemu_plugin_register_vcpu_insn_exec_cb(insn, set_phase, QEMU_PLUGIN_CB_NO_REGS,
                                                   (void *)(uintptr_t)(b[1] & 0x7F));
        else if (sz == 1 && b[0] == 0xF4)
            qemu_plugin_register_vcpu_insn_exec_cb(insn, on_hlt, QEMU_PLUGIN_CB_NO_REGS, NULL);
        else if (sz == 2 && b[0] == 0xCD)
            qemu_plugin_register_vcpu_insn_exec_cb(insn, on_int, QEMU_PLUGIN_CB_NO_REGS, NULL);
    }
}

static void finish(qemu_plugin_id_t id, void *u)
{
    (void)id; (void)u;
    GHashTableIter it;
    gpointer k, v;
    g_hash_table_iter_init(&it, tbs);
    while (g_hash_table_iter_next(&it, &k, &v)) {
        struct tbi *t = v;
        for (int p = 1; p < NPH; p++)
            if (t->cnt[p])
                fprintf(out, "%d %llx %llu %u\n", p, (unsigned long long)t->pc,
                        (unsigned long long)t->cnt[p], t->n);
    }
    for (int p = 1; p < NPH; p++)
        if (tot[p])
            fprintf(out, "T %d %llu %llu %llu\n", p, (unsigned long long)tot[p],
                    (unsigned long long)hlts[p], (unsigned long long)ints[p]);
    fclose(out);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info,
                                           int argc, char **argv)
{
    const char *path = "qprof.out";
    if (!info->system_emulation)
        return -1;
    for (int i = 0; i < argc; i++)
        if (!strncmp(argv[i], "out=", 4))
            path = argv[i] + 4;
        else if (!strncmp(argv[i], "phase=", 6))
            phase = (unsigned)atoi(argv[i] + 6) % 32;   /* count from the start */
    if (!(out = fopen(path, "w")))
        return -1;
    tbs = g_hash_table_new(g_int64_hash, g_int64_equal);
    qemu_plugin_register_vcpu_tb_trans_cb(id, translate);
    qemu_plugin_register_atexit_cb(id, finish, NULL);
    return 0;
}
