/* KERNEL32.DLL for win98rw: shared declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef K32_H
#define K32_H
#define _KERNEL32_
#define WIN32_LEAN_AND_MEAN
/* the last argument changed type between mingw-w64 releases: hide the
 * header's prototype so ours builds with old and new headers */
#define ReadConsoleA ReadConsoleA_mingw
#define ReadConsoleW ReadConsoleW_mingw
#include <windows.h>
#undef ReadConsoleA
#undef ReadConsoleW

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

#define EXPORT __declspec(dllexport)

/* Handed over by W32RUN.COM (w32/w32run.asm) */
struct w32boot {
    u32 size;
    u32 cmdline;        /* linear: program and arguments */
    u32 k32path;        /* linear: path of KERNEL32.DLL */
    u32 xbuf;           /* linear: DOS transfer buffer */
    u32 xbuflen;
    u16 rmseg;          /* its real-mode segment */
    u16 envseg, psp, flatcs, flatds, pad;
};
extern struct w32boot boot;

/* DPMI real-mode call structure */
struct rm {
    u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
} __attribute__((packed));

/* the DOS transfer buffer: XB_DATA bytes of data, then the rm struct */
#define XB_DATA 0x7E00u
extern u8 *xb;                              /* = boot.xbuf */
static inline u16 xb_off(const void *p) { return (u16)((u32)p - ((u32)boot.rmseg << 4)); }

int rm_int(u8 vec, struct rm *r);           /* 0 or -1 if the call failed */
int dos(struct rm *r);                      /* INT 21h; returns CF */
void dbg(const char *fmt, ...);             /* QEMU debug console when tracing */
void note(const char *fmt, ...);            /* debug console and stderr, always */

/* DPMI */
u32 dpmi_alloc(u32 addr, u32 size, u32 *handle);   /* linear or 0 */
void dpmi_free(u32 handle);
u16 dpmi_sel(u32 base, u32 limit, u16 rights);

/* tiny libc */
void *memcpy(void *d, const void *s, u32 n);
void *memset(void *d, int c, u32 n);
void *memmove(void *d, const void *s, u32 n);
int memcmp(const void *a, const void *b, u32 n);
u32 strlen(const char *s);
int stricmp_(const char *a, const char *b);
char *strcpy_(char *d, const char *s);
int vsnprintf_(char *buf, u32 size, const char *fmt, __builtin_va_list ap);

/* modules (pe.c) */
struct module {
    struct module *next;
    u32 base, size, entry;
    int is_dll, refs;
    char path[128];
    const char *name;   /* in path */
};
extern struct module *modules, *exe_mod, *k32_mod;
struct module *pe_load(const char *name, DWORD *err);
u32 pe_export(struct module *m, const char *name, u32 ordinal);
struct module *mod_by_base(u32 base);
struct module *mod_by_name(const char *name);

/* handles (api.c) */
void k32_init_api(void);
extern DWORD last_error;
#define SETERR(e) (last_error = (e))

/* console handles (api.c) and the console (console.c) */
int con_obj(HANDLE h);                      /* the console object, or -1 */
HANDLE con_handle(int obj);
void con_init(void);
HANDLE con_std(u32 i);                      /* console handle for std handle i, or NULL */
HANDLE con_open(const char *name, DWORD access);
BOOL con_read_file(int obj, void *buf, DWORD n, DWORD *got);
BOOL con_write_file(int obj, const void *buf, DWORD n, DWORD *put);
void con_close(int obj);
void con_exit(void);

/* entry.S */
void k32_exit_to_dos(u32 code) __attribute__((noreturn));
u32 k32_call_on_stack(u32 fn, u32 sp);
u32 k32_run_exe(struct module *m);      /* api.c: TEB, stack, entry point */
#endif
