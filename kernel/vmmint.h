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

/* A VxD's callbacks in a table of max. 0: no room; not in it. */
int vmm_list_add(u32 *list, u32 *n, u32 max, u32 proc);
int vmm_list_del(u32 *list, u32 *n, u32 proc);
#define SETF(f, bit, on) ((f)->eflags = (on) ? (f)->eflags | (bit) : (f)->eflags & ~(u32)(bit))
#define EFL_ZF 0x40u

u32 vmm_handle(struct vm *v);               /* VM handle (control block) */
struct vm *vmm_vm_of(u32 handle);           /* NULL if not a live VM */
u32 vmm_call(u32 proc, struct cregs *c);    /* call VxD code; returns EFLAGS */
extern u32 vxd_events;                     /* event and time-out procedures at work on this stack */
void *vmm_guard_swap(void *g);              /* another kernel stack runs: its calls into the mini-VDD */
int vmm_in_failed(u32 addr);                /* code of a mini-VDD that failed */
int vmm_mini_failed(void);                  /* the display driver's mini-VDD is not called any more */
u32 vmm_thunk(u32 id, void (*h)(struct sregs *));
u32 vmm_centry(u32 fn);
int vmm_hook_v86_int(u32 vec, u32 proc);    /* Hook_V86_Int_Chain: 0 if there is no memory */
int vmm_v86_callback(u32 proc, u32 ref, u32 *addr);  /* Allocate_V86_Call_Back: 0 if none is left */

/* Built-in devices: DDB with a service table of thunks. */
struct builtin_svc { u32 n; void (*h)(struct sregs *); };
void vmm_builtin(struct ddb *d, u32 *tab, u32 n, const struct builtin_svc *s, u32 ns);
#define VMM_BUILTIN(d, tab, svcs) vmm_builtin(d, tab, NELEM(tab), svcs, NELEM(svcs))
void svc_version_4(struct sregs *f);        /* Get_Version: 4.00, our choice where a device's own is not known */
void svc_ok(struct sregs *f);               /* a service with nothing to do: CF clear */
void vmm_wait_irq(void);                    /* sleep until an interrupt came and its events ran; keeps IF */

/* System_Control message to one device; EAX it returned in *eax. */
int vmm_control(struct ddb *d, u32 msg, u32 ebx, u32 edx, u32 esi, u32 edi, u32 *eax);
int vmm_control_ecx(struct ddb *d, u32 msg, u32 ebx, u32 ecx, u32 edx, u32 esi, u32 edi, u32 *eax);
u32 vmm_ccall5(u32 proc, u32 a, u32 b, u32 c, u32 d, u32 e);  /* cdecl VxD code */
u32 vmm_ccall6(u32 proc, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f);

/* appy.c: application time and posted messages, for the SHELL device */
int appy_sleep(u32 ms);             /* a callback at application time waits, others run; 0: not in one */
struct shexpacket;
u32 appy_execute(const struct shexpacket *p);
int appy_devchange(u32 event, const u32 *data);
int appy_error_box(const u16 *b, const char *caption, const char *text);
void appy_init(void);
u32 appy_available(void);
u32 appy_call(u32 proc, u32 ref, u32 flags, u32 ms);
void appy_cancel(u32 h);
u32 appy_post(u32 hwnd, u32 msg, u32 wp, u32 lp, u32 proc, u32 ref);
u32 appy_call_dll(u32 dll, u32 proc, u32 n, u32 args);
u32 appy_load(u32 dll);
void appy_free(u32 h);
u32 appy_proc(u32 h, u32 proc);
u64 appy_local_alloc(u32 fl, u32 n, u32 buf);
void appy_local_free(u32 p);

extern struct ddb shell_ddb, vwin32_ddb, vtd_ddb, vkd_ddb, vmd_ddb, ddraw_ddb, dsound_ddb;
u32 dsound_vxd_driver(int n, u32 *flags);
int dsound_in_use(u32 drv);
u32 vmm_seg_base(struct vm *v, u16 seg);
void vxdsys_services(void);
void perf_services(void);           /* performance counters (perf.c) */
struct rkey;
void perf_query(struct rkey *k, const char *name);
void vmcpd_services(void);          /* the coprocessor device (vmcpd.c) */
struct vm *vmm_thread_vm(u32 h);    /* the VM of a thread handle, NULL: none */
void vpowerd_services(void);        /* power management for VxDs (vpowerd.c) */
int vpower_handlers(void);
u32 vpower_suspend(int standby, int critical);
void vpower_ints_off(int standby, int resume);
void vpower_resume(int standby, int critical);
struct apm_regs { u32 eax, ebx, ecx, edx, esi, edi; };
u32 apm_version(void);              /* 0: no APM BIOS in use */
u32 apm_call(u32 ax, u32 bx, u32 cx, struct apm_regs *a);  /* 0 or 100h | the BIOS's code */
u32 apm_sleep(u32 state, int flush);    /* 1 standby, 2 suspend; back when the machine woke */
extern struct ddb perf_ddb, vmcpd_ddb, vpowerd_ddb;
extern struct ddb vpicd_ddb, vdmad_ddb, configmg_ddb, mmdevldr_ddb, v86mmgr_ddb, vxdldr_ddb, vdd_ddb, pci_ddb;
void pcivxd_services(void);
#define TAB_FN(tab, n, fn) ((tab)[n] = (u32)(fn))   /* a cdecl service */
void vdd_services(void);
void vdd_report(void);
int vdd_registering(void);
int vdd_read_edid(u32 display_node, u8 *edid);  /* 128 bytes at boot; 1 if there is one */
int vmm_bios_edid(u8 *edid);
extern int vmm_trace;
void vpicd_services(void);
void vdmad_services(void);
void configmg_services(void);
void v86mmgr_services(void);
void vxdldr_services(void);
void configmg_boot(struct ddb *const *devs, const char *const *files, u32 n);
void configmg_pci(void);
void isapnp_scan(void);                     /* nodes for the ISA Plug and Play cards */
void configmg_root_display(void);          /* a VL or ISA display adapter from Enum\ROOT, without a PCI one */
void configmg_pm_api(struct regs *r);
u32 configmg_node_of(const char *id);
u32 configmg_node_driver(u32 dn);          /* vendor API 44Ah */
u32 configmg_setup_node(u32 dn);           /* vendor API 44Bh: 0, or CR_* */
u32 configmg_node_info(u32 dn, u32 *status, u32 *problem, void *cmconfig);  /* vendor API 449h */

u32 configmg_display_node(char *driver, u32 cap);
struct monitor_info;
u32 configmg_monitor(struct monitor_info *m, u32 w, u32 h, int any_rate);
struct rkey *configmg_display_key(char *id, u32 cap);   /* its driver's DEFAULT key and device id, or NULL */
void configmg_display_failed(void);         /* the node's problem: its driver did not start */
const char *dispdrv_begin(void);            /* dispdrv.c: the installed driver's mini-VDD to load, or NULL */
void dispdrv_end(const char *const *files, u32 n);
int vmm_write_file(const char *path, const char *data, u32 len);    /* small files, at boot */
void vmm_delete_file(const char *path);
u32 vmm_read_file(const char *path, u32 *len);  /* through DOS into frames */
/* The same; on failure *err = 1 not opened, 2 read error, 3 no memory. */
u32 vmm_load_file(const char *path, u32 *len, u32 *err);
int vmm_boot_io(void);                      /* DOS file I/O possible (during boot) */
const char *vmm_windir(void);               /* "A:\" style, with the backslash */

/* vmm.c: devices that VXDLDR loads and unloads */
struct ddb *vmm_dev_by_id(u32 id);          /* loaded or built in, NULL if none */
struct ddb *vmm_dev_by_name(const char *name);  /* by DDB name, without case */
int vmm_is_builtin(const struct ddb *d);       /* one of the kernel's own devices */
int vmm_add_device(struct ddb *d, const char *file);    /* 0 if the table is full */
void vmm_remove_device(struct ddb *d);
int vmm_dyn_control(struct ddb *d, u32 msg);    /* Sys_Dynamic_Device_Init/Exit: 1 if ok */
void vmm_v86_api_addr(struct ddb *d, u16 *seg, u16 *off);  /* 0:0 if it has none */

/* V86 code during boot, and rminit.c: real-mode initialisation */
void vmm_run_v86(struct regs *r);
void vmm_nest_stub(u16 *seg, u16 *off);
int vmm_real_init(const struct le_image *img, struct ddb *d);  /* 0: the VxD must not be loaded */

/* vxdldr.c: for CONFIGMG. 0 or a VXDLDR_ERR_* code. */
#define VXDLDR_INIT_DEVICE 1
u32 vxdldr_load(const char *file, u32 flags, struct ddb **ddb, u32 *handle);
int vxdldr_pending(u32 handle);             /* loaded with flags 0, not initialised yet */
void vxdldr_init_done(u32 handle, int ok);  /* ok: it stays; else it is dropped */
void vxdldr_unload_handle(u32 handle);
/* A dynamic VxD from a file image in memory (KERNEL32 read it): loaded and
 * initialised, or counted once more if it is loaded. */
u32 vxdldr_load_image(const u8 *f, u32 len, const char *file, struct ddb **ddb, u32 *handle);
struct ddb *vxdldr_static_of(const u8 *f, u32 len);  /* the boot-time device an image names, or NULL */
struct ddb *vxdldr_duplicate(void);       /* after a load failed: the same VxD, there already under its device id */
u32 vxdldr_release(u32 handle);
int vxdldr_module(u32 i, u32 *ddb, u32 *nobj, u32 *base, u32 *size);  /* 0 after the last */             /* one load less; the last one unloads */


/* ios.c */
extern struct ddb ios_ddb, ifs_ddb, vcache_ddb, vcdfsd_ddb;
void ios_services(void);
void ios_boot(void);
void ios_timer(void);
void ios_poll_async(void);
int ios_next_timeout(u32 *due);              /* when its first time-out is due, 0: none */
void vmm_signal_semaphore(u32 h);
/* Names (8.3) of the files matching a DOS wildcard path, at most max. */
u32 vmm_list_files(const char *pattern, char (*names)[13], u32 max);
u32 configmg_ide_node(u32 channel);         /* an IDE channel's controller node, 0 if none */

/* config.c: SYSTEM.INI and the registry */
struct rkey;
void config_load(const char *dir);
u32 config_reg_call(u32 n, const u32 *args);
void config_services(void (*creg)(u32, const void *), void (*reg)(u32, void (*)(struct sregs *)));
void vmmpage_services(void (*creg)(u32, const void *), void (*reg)(u32, void (*)(struct sregs *)));
u32 vmmpage_alloc(u32 n);                  /* PG_VM block with replaceable page mappings */
void vmmpage_open_to_ring3(void);             /* its _PageAllocate blocks user accessible */
u32 vmmpage_alloc_count(u32 h);
int vmmpage_owned(u32 lin);
int vmmpage_selftest(void);
int vmmpage_free(u32 h);                    /* _PageFree of a reservation: 1 if it was one */
u32 vmm_page_count(u32 h);                  /* _PageAllocate block, 0 for an unknown handle */
u32 vmmev_vm_timeout(u32 proc, u32 ref, u32 vm, u32 ms);
u32 vmmev_global_event(u32 proc, u32 ref);
void vmmev_cancel_timeout(u32 h);
void vmmev_cancel_event(u32 h);
void vmmev_services(void (*reg)(u32, void (*)(struct sregs *)));
/* vmmfault.c, vmmv86.c, vmmsched.c */
void vmmfault_services(void (*reg)(u32, void (*)(struct sregs *)));
void vmmv86_services(void (*creg)(u32, const void *), void (*reg)(u32, void (*)(struct sregs *)));
void vmmsched_services(void (*creg)(u32, const void *), void (*reg)(u32, void (*)(struct sregs *)));
struct vm *vmmv86_owner(uptr lin, u32 *page);
u32 vmmv86_nul_frame(u32 handle);           /* _GetNulPageHandle's page, 0 for any other handle */
void vmm_enter_must(void);
void vmm_leave_must(void);
int vmm_must_wait(struct vm *v, int close);
int vmm_must_resume(struct vm *v);
int vmm_suspend(struct vm *v);              /* vmm.c: Suspend_VM */
u32 *vmm_status(struct vm *v);              /* its CB_VM_Status */
struct vm *vmm_vm_of_thread(u32 thread);
u32 vmm_init_stage(void);                   /* 0 until Sys_Critical_Init is over */
u32 vmm_client(struct vm *v);               /* its Client_Reg_Struc */
u32 configmg_registry_path(struct ddb *d, char *buf, u32 n);  /* bytes with the NUL, 0 if none */
int config_boolean(const char *v);          /* a profile Boolean: 1, 0, -1 if it is none */
const char *config_profile(const char *sec, const char *key, const char *after);
struct rkey *config_dev_key(const char *devid, int software, const char *sub, int create);
#endif
