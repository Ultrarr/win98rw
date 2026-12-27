/* W16HOST.DLL: a Win16 subsystem inside a Win32 process, for 16-bit
 * Windows 98 drivers (the display .DRV first). Loads NE modules into LDT
 * segments, calls them from 32-bit code and gives them the KERNEL and
 * DIBENG entry points they import, implemented in 32-bit C.
 * Specification: docs/cleanroom/win16-display.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W16_H
#define W16_H

#include "../w32/lib/mini.h"
typedef signed int s32;

#define W16_MAXMOD 64

/* a far pointer of the 16-bit world: selector in the high word */
typedef u32 segptr;
#define SEGPTR(sel, off) (((u32)(u16)(sel) << 16) | (u16)(off))
#define SELOF(p) ((u16)((p) >> 16))
#define OFFOF(p) ((u16)(p))

struct w16seg {
    u32 lin;            /* flat address of the segment's memory */
    u32 size;           /* bytes allocated (limit + 1) */
    u16 sel;            /* LDT selector */
    u16 flags;          /* NE segment flags */
    u32 heap, heaplen;  /* automatic data segment: where the local heap may go */
};

struct w16builtin;

struct w16mod {
    char name[9];       /* module name, upper case */
    char path[128];
    int builtin;        /* 1: one of ours (KERNEL, DIBENG, ...) */
    const struct w16builtin *bi;
    u8 *image;          /* the whole NE file (resources, names) */
    u32 imagelen;
    u32 ne;             /* offset of the NE header in image */
    u16 flags;          /* NE header flags */
    u16 nseg;
    struct w16seg *seg; /* nseg entries, allocated with the module */
    u16 autods;         /* 1-based automatic data segment number, 0 none */
    u16 hmod;           /* module handle: a selector over the NE header */
    u16 refs;
    struct w16mod **imp; /* while loading: the modules its reference table names */
};

/* registers for a call into 16-bit code and what it returned */
struct w16regs {
    u32 eax, ebx, ecx, edx, esi, edi;
    u16 ds, es;
    u32 ebp;                    /* only on the way in */
};

/* a QT_Thunk call: the caller's registers, the bytes the routine popped */
struct w16qt {
    u32 edi, esi, ebx, ebp;
    u32 popped;
};

/* thunk.S */
extern u16 w16_flat_cs, w16_flat_ds, w16_flat_ss, w16_flat_fs, w16_flat_gs;
extern u32 w16_saved_esp, w16_jret[2], w16_ret_flags;
void w16_ret32(void);
void w16_entry32(void);
void w16_dispatch(u32 sp, u32 ss);
void w16_quick_ret(void);
u32 w16_quick_asm(u32 target_off, u32 target_sel, u32 ss, u32 sp);
u32 w16_call16_asm(u32 target_off, u16 target_sel, u16 ss, u16 sp, struct w16regs *r);

/* host.c */
extern u16 w16_stack_sel;
extern u32 w16_stack_lin;
extern int w16_trace;
void w16_log(const char *fmt, ...);
u16 w16_sel_new(u32 base, u32 limit, int code);
void w16_sel_free(u16 sel);
u16 w16_sels_new(const void *p, u32 size, u16 *n);  /* over any size: *n selectors 8 apart */
void w16_sels_free(u16 sel, u32 n);
int w16_dos_free(u16 sel);          /* GlobalDOSFree: DPMI 0101h, counted as a free */
u32 w16_sel_base(u16 sel);
u32 w16_sel_limit(u16 sel);
int w16_sel_set(u16 sel, u32 base, u32 limit);
u16 w16_sel_rights(u16 sel);
void *w16_lin(segptr p);        /* 16:16 -> flat, 0 for a null pointer */
u32 w16_call(segptr fn, struct w16regs *r, const u16 *args, int nwords);
EXPORT u32 WINAPI W16_CallBytes(segptr fn, u8 *bytes, u32 n, u32 map, struct w16regs *r);
u16 w16_stub(const struct w16builtin *b, int idx);
u16 w16_thunk_sel(void);
u16 w16_sl01_code(u16 to);   /* the code C16ThkSL01's stubs jump to */
extern u16 w16_task_ss;
u32 w16_start_task(segptr fn, struct w16regs *r, u16 ss, u16 sp);
/* task16.c */
int w16_task_running(void);
u16 w16_task_env(void);
struct w16mod *w16_task_mod(void);  /* the calling process's program, 0 if it is no task */
struct w16frame;
u32 InitTask16(struct w16frame *f);

/* ne.c */
struct w16mod *w16_load(const char *path);
struct w16mod *w16_load_task(const char *path);
void w16_unload_task(struct w16mod *m);
void w16_unload_dll(struct w16mod *m);
extern u32 w16_loads;              /* modules loaded from files so far */
struct w16mod *w16_load_system(const char *name);
struct w16mod *w16_open(const char *path);
struct w16mod *w16_find(const char *name);
struct w16mod *w16_find_file(const char *file);
struct w16mod *w16_by_handle(u16 h);
struct w16mod *w16_by_sel(u16 sel);            /* the module owning a segment selector */
struct w16mod *w16_of_inst(u16 h);             /* either */
/* its automatic data segment, 0 none */
static inline u16 w16_ds_of(const struct w16mod *m) { return m->autods ? m->seg[m->autods - 1].sel : 0; }
static inline int w16_exists(const char *path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }
HANDLE w16_open_read(const char *path);
u8 *w16_read_all(HANDLE h, u32 max, u32 *len);  /* a file of up to max bytes and zeros after it (mem_free); h closed */
/* kernel16.c: LoadLibrary's search (as given, next to the caller, the
 * system directory) and the handle it returns */
struct w16mod *w16_load_lib(const char *name, u16 caller_cs);
u16 w16_mod_handle(struct w16mod *m);
void w16_res_drop(struct w16mod *m);           /* forget its FindResource handles */
void w16_class_drop(u16 sel);                  /* dialog16.c: classes with procedures in sel */
int w16_boot_driver(const char *name);         /* user16.c: 0 if it did not load */
segptr w16_proc(struct w16mod *m, u16 ord);
segptr w16_proc_name(struct w16mod *m, const char *name);
int w16_resource(struct w16mod *m, segptr type, segptr name, u32 *off, u32 *len);
extern struct w16mod w16_mods[W16_MAXMOD];

/* built-in modules: an entry point is a 16-bit stub that ends up in fn
 * with the caller's frame; argbytes is what the stub's RETF pops */
struct w16frame {
    u32 edi, esi, ebp, esp, ebx, edx, ecx, eax;     /* PUSHAD */
    u32 gs, fs, es, ds;
    u32 id;
    u16 ip, cs;
    u8 args[];          /* the Pascal arguments, last argument first */
};

struct w16entry {
    u16 ord;
    u16 argbytes;
    const char *name;
    u32 (*fn)(struct w16frame *f);  /* returns DX:AX */
    u32 constant;       /* fn == 0: a value; W16_SEG|seg: a selector for that paragraph */
};

#define W16_SEG 0x10000u

struct w16builtin {
    const char *name;
    const struct w16entry *e;
    int n;
};

/* spec16.c: every entry of the Win16 system modules, for the stubs of
 * the ones we do not implement (argbytes 255: not known) */
struct w16known { u16 ord; u8 argbytes; const char *name; };
struct w16knownmod { const char *name; const struct w16known *e; int n; };
extern const struct w16knownmod w16_known[];
extern const int w16_nknown;
const struct w16known *w16_known_ord(const char *mod, u16 ord);
const struct w16known *w16_known_name(const char *mod, const char *name);
u16 w16_unimpl(const char *mod, const struct w16known *k);
/* setupx16.c: a DEVICE_INFO for the device manager's property pages */
segptr w16_devinfo_new(const char *desc, const char *sub, const char *cls);
u32 w16_devinfo_free(segptr di);        /* its Flags */
u32 w16_su_create_page(struct w16frame *f);
void w16_psp_destroy(segptr psp);       /* sys16.c: DestroyPropertySheetPage */
int w16_host_init(void);
void w16_lock(void);
void w16_unlock(void);
int w16_lock_drop(void);         /* while a built-in entry waits */
void w16_lock_take(int n);

extern const struct w16builtin w16_kernel, w16_dibeng, w16_user, w16_ddhal, w16_gdi, w16_mmsystem, w16_toolhelp,
    w16_win87em, w16_setupx, w16_commctrl, w16_ver, w16_lzexpand, w16_shell, w16_ole2nls, w16_keyboard,
    w16_commdlg, w16_ddeml;
const struct w16builtin *w16_builtin(const char *name);
extern int w16_pop;              /* bytes the current entry pops, if not argbytes */
extern int w16_carry;               /* >= 0: what the caller finds in the carry flag (DOS3Call) */

/* Pascal argument helpers: argument i of n, counted from the first */
static inline u16 arg_w(struct w16frame *f, int off) { return *(u16 *)(f->args + off); }
static inline u32 arg_d(struct w16frame *f, int off) { return *(u32 *)(f->args + off); }
#define A(f, o) arg_w(f, o)
#define S(f, o) ((int)(s16)arg_w(f, o))
#define D(f, o) arg_d(f, o)
#define P(f, o) ((char *)w16_lin(arg_d(f, o)))
/* a class, resource or property name: a string, or a number (selector 0) */
static inline const char *w16_name(segptr p) { return SELOF(p) ? w16_lin(p) : (const char *)(u32)OFFOF(p); }
/* a string for the trace */
static inline const char *nz(const char *s) { return s ? s : ""; }
/* a dword as two words of an argument list, the first pushed first */
#define DW(v) (u16)((u32)(v) >> 16), (u16)(u32)(v)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define BUILTIN(name, table) { name, table, COUNT(table) }
/* a call that waits, without the Win16 lock (w16_lock_drop) */
#define UNLOCKED(call) ({ int l_ = w16_lock_drop(); __typeof__(call) r_ = (call); w16_lock_take(l_); r_; })

/* dos16.c: INT 21h of 16-bit code; CF out */
int w16_int21(struct w16frame *f);
/* DOS file handles (5-19) of 16-bit code, shared by INT 21h, KERNEL and LZ */
HANDLE w16_file(u16 h);
u16 w16_file_new(HANDLE w);         /* FFFFh (and w closed) when full or invalid */
int w16_file_close(u16 h);

/* kernel16.c */
u16 w16_const_sel(u32 lin);
u16 w16_gcopy(const void *p, u32 n);     /* a global block holding a copy */
void *w16_gmem(u16 h, u32 *size);
void w16_gfree(u16 h);
/* dde16.c: the WM_DDE_* messages' lParam between the 16-bit and 32-bit forms */
int w16_is_dde(u32 m);
u32 w16_dde_to32(HWND to, u16 m, u16 from, u32 lp16, int posted);
u32 w16_dde_to16(HWND to, u32 m, u32 from, u32 lp);
/* entries that only answer: 0, 1 */
u32 w16_ret0(struct w16frame *f), w16_ret1(struct w16frame *f);
u32 LoadString16(struct w16frame *f);           /* USER's, over the resources of ne.c */
void upcase(char *s);
/* runs a program (exe 0: named by the command line) to its end; 0: it did not start */
int w16_run(const char *exe, char *cmd, DWORD *code);

#endif
