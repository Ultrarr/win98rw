/* SPDX-License-Identifier: GPL-2.0-or-later
 * NTOSKRNL.EXE's start (docs/WDM.md): NTKERN.VXD has loaded it and calls
 * W98NtkInit with the kernel's services, its loader and the devices
 * CONFIGMG found; we start the kernel parts, then the devices' drivers.
 * Our design. */
#include "ntk.h"

const struct ntk_kapi *kapi;
const struct ntk_loader *ldr;
int ntk_trace;

/* an API we export without an implementation: said once per name */
void ntk_stub(const char *name)
{
    static const char *said[64];
    for (int i = 0; i < 64; i++) {
        if (said[i] == name)
            return;
        if (!said[i]) {
            said[i] = name;
            break;
        }
    }
    ntk_log("ntoskrnl: %s is not implemented\n", name);
}

const char *ntk_where(const void *code)
{
    static char s[48];
    struct ntk_module *m = ldr->at((uint32_t)code);
    ntk_fmt(s, sizeof s, "%s+%x", m ? m->name : "?", m ? (uint32_t)code - m->base : 0);
    return s;
}

/* NTKERN, for a GART miniport (kernel/gart.c): the kernel's table for
 * the pool, the log and PCI.DLL; no devices, no scheduler */
void __cdecl W98NtkAttach(const struct ntk_kapi *k, const struct ntk_loader *l)
{
    if (!kapi) {
        kapi = k;
        ldr = l;
    }
}

/* the number of devices started */
int __cdecl W98NtkInit(const struct ntk_kapi *k, const struct ntk_loader *l, const struct ntk_devs *devs)
{
    kapi = k;
    ldr = l;
    if (k->version != NTK_API_VERSION || k->size < sizeof *k) {
        k->log("ntoskrnl: kernel interface %u, not %u\n", k->version, NTK_API_VERSION);
        return 0;
    }
    const char *t = k->getenv("W98RW_NTKTRACE");
    ntk_trace = t && *t ? (*t >= '0' && *t <= '9' ? *t - '0' : 1) : 0;
    ke_init();
    USHORT fs = ntk_fs_enter();
    kapi->set_vcall(io_vcall);
    int n = io_start_devices(devs);
    ke_service();
    ntk_fs_leave(fs);
    ntk_log("ntoskrnl: %u of %u device(s) started\n", n, devs->n);
    return n;
}
