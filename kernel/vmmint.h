/* SPDX-License-Identifier: GPL-2.0-or-later
 * Shared between the VMM (vmm.c) and the devices built into the kernel
 * (vpicd.c, vdmad.c) that VxDs call as if they were VxDs. */
#ifndef VMMINT_H
#define VMMINT_H
#include "kernel.h"

struct ddb {
    u32 next;
    u16 sdk_version, req_device;
    u8 major, minor;
    u16 flags;
    char name[8];
    u32 init_order, control, v86_api, pm_api, v86_csip, pm_csip;
    u32 ref_data, svc_table, svc_size, win32_svc, prev, size, r1, r2, r3;
};

/* PUSHAD + PUSHFD frame of a register service (vxdcall.asm) */
struct sregs {
    u32 edi, esi, ebp, esp, ebx, edx, ecx, eax;
    u32 eflags, handler, id, ret;
};

struct cregs { u32 eax, ebx, ecx, edx, esi, edi, ebp; };

#define SETF(f, bit, on) ((f)->eflags = (on) ? (f)->eflags | (bit) : (f)->eflags & ~(u32)(bit))
#define EFL_ZF 0x40u

u32 vmm_handle(struct vm *v);               /* VM handle (control block) */
struct vm *vmm_vm_of(u32 handle);           /* NULL if not a live VM */
u32 vmm_call(u32 proc, struct cregs *c);    /* call VxD code; returns EFLAGS */
u32 vmm_thunk(u32 id, void (*h)(struct sregs *));
void vmm_unimpl(struct sregs *f);           /* log once, CF = 1 */

/* Built-in devices: DDB with a service table of thunks. */
struct builtin_svc { u32 n; void (*h)(struct sregs *); };
void vmm_builtin(struct ddb *d, u32 *tab, u32 n, const struct builtin_svc *s, u32 ns);

extern struct ddb vpicd_ddb, vdmad_ddb;
void vpicd_services(void);
void vdmad_services(void);
#endif
