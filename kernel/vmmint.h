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
    char name[8] __attribute__((nonstring)); /* blank-padded, no NUL */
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

const char *vmm_getenv(const char *name);   /* the loader's DOS environment */
/* System_Control message to one device; EAX it returned in *eax. */
int vmm_control(struct ddb *d, u32 msg, u32 ebx, u32 edx, u32 esi, u32 edi, u32 *eax);
u32 vmm_ccall5(u32 proc, u32 a, u32 b, u32 c, u32 d, u32 e);  /* cdecl VxD code */

extern struct ddb vpicd_ddb, vdmad_ddb, configmg_ddb, mmdevldr_ddb;
void vpicd_services(void);
void vdmad_services(void);
void configmg_services(void);
void configmg_boot(struct ddb *const *devs, const char *const *files, u32 n);
struct ddb *vmm_load_device(const char *name, int init, u32 *err);
u32 vmm_read_file(const char *path, u32 *len);  /* through DOS into frames */

/* config.c: SYSTEM.INI and the registry */
struct rkey;
void config_load(const char *dir);
u32 config_reg_call(u32 n, const u32 *args);
void config_services(void (*creg)(u32, const void *), void (*reg)(u32, void (*)(struct sregs *)));
const char *config_profile(const char *sec, const char *key, const char *after);
struct rkey *config_dev_key(const char *devid, int software, const char *sub, int create);
#endif
