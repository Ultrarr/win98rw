/* MSVCRT.DLL for win98rw: the C++ side of Visual C++ programs. Catching
 * C++ exceptions (__CxxFrameHandler), _EH_prolog, setjmp/longjmp with
 * frame unwinding (_setjmp3, longjmp, __CxxLongjmpUnwind), dynamic_cast
 * (__RTDynamicCast) and the std::exception class.
 *
 * Written from the public descriptions of the Visual C++ 5/6 exception
 * and RTTI data (the compiler emits them; the layouts are the ABI):
 *
 * A function with C++ unwinding registers an FS:[0] record below EBP:
 *   EBP-10h  ESP at the try            EBP-08h  the handler (a thunk that
 *   EBP-0Ch  next record                        loads EAX = FuncInfo and
 *   EBP-04h  the current state                  jumps to __CxxFrameHandler)
 * FuncInfo: magic 1993052xh, number of states, the unwind map (per state:
 * the state it goes back to, the destructor action to run), the try
 * blocks (lowest and highest state inside the try, highest state of its
 * catches, the catches: adjectives, TypeDescriptor, offset of the catch
 * object from EBP, the catch block). A catch block runs with the frame's
 * EBP and returns the address to continue at.
 * A throw raises E06D7363h with the object and its ThrowInfo: attributes,
 * destructor, the list of CatchableTypes it can be caught as (properties,
 * TypeDescriptor, this-displacement, size, copy constructor).
 * A TypeDescriptor is (vftable, spare, decorated name); two are the same
 * type if they are the same object or have the same name.
 *
 * Limits (our choice): exception specifications are ignored; one current
 * exception per process for rethrow; catch(...) also catches structured
 * exceptions, as Visual C++ 6 code expects.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "crt.h"

K32 void RaiseException(u32, u32, u32, const u32 *);
K32 void RtlUnwind(void *, void *, void *, void *);
int CDECL strcmp(const char *, const char *);
char *CDECL strcpy(char *, const char *);

#define CXX_CODE 0xE06D7363u
#define UNWINDING 6

typedef struct {
    u32 code, flags;
    void *rec, *addr;
    u32 nparams;
    u32 info[15];
} xrecord;

typedef struct { void *vft, *spare; char name[1]; } type_desc;
typedef struct { int mdisp, pdisp, vdisp; } pmd;
typedef struct { u32 props; type_desc *type; pmd disp; int size; void *copy; } catchable;
typedef struct { int n; catchable *t[1]; } catchable_list;
typedef struct { u32 attr; void *dtor; void *fwd; catchable_list *types; } throw_info;
typedef struct { u32 adj; type_desc *type; int disp; void *handler; } handler_type;
typedef struct { int low, high, catch_high, ncatch; handler_type *catches; } try_block;
typedef struct { int to; void *action; } unwind_entry;
typedef struct {
    u32 magic;
    int nstates;
    unwind_entry *unwind;
    u32 ntry;
    try_block *tries;
} func_info;
typedef struct cxx_frame {
    struct cxx_frame *next;
    void *handler;
    int state;
} cxx_frame;

/* call fn with EBP = ebp; fn returns in EAX (a destructor action or a
 * catch block) */
static u32 __attribute__((noinline)) call_ebp(void *fn, u32 ebp)
{
    u32 r;
    __asm__ volatile("pushl %%ebp\n\t"
                     "movl %2, %%ebp\n\t"
                     "call *%1\n\t"
                     "popl %%ebp"
                     : "=a"(r)
                     : "r"(fn), "r"(ebp)
                     : "ebx", "ecx", "edx", "esi", "edi", "memory", "cc");
    return r;
}

static void __attribute__((noinline)) call_this(void *fn, void *self)
{
    __asm__ volatile("call *%0" : : "r"(fn), "c"(self) : "eax", "edx", "memory", "cc");
}

static void __attribute__((noinline)) call_this1(void *fn, void *self, u32 a)
{
    __asm__ volatile("pushl %2\n\tcall *%0" : : "r"(fn), "c"(self), "r"(a) : "eax", "edx", "memory", "cc");
}

static void __attribute__((noinline)) call_this2(void *fn, void *self, u32 a, u32 b)
{
    __asm__ volatile("pushl %3\n\tpushl %2\n\tcall *%0"
                     : : "r"(fn), "c"(self), "r"(a), "r"(b) : "eax", "edx", "memory", "cc");
}

static u32 frame_ebp(cxx_frame *f) { return (u32)f + 12; }

/* run the destructor actions from the frame's state back to 'to' */
static void unwind_to(cxx_frame *f, const func_info *fi, int to)
{
    int s = f->state;
    while (s != to && s >= 0 && s < fi->nstates) {
        const unwind_entry *e = &fi->unwind[s];
        f->state = e->to;
        if (e->action)
            call_ebp(e->action, frame_ebp(f));
        s = e->to;
    }
    f->state = to;
}

static void *adjust(void *obj, const pmd *d)
{
    char *p = obj;
    if (d->pdisp >= 0) {
        int *vbt = *(int **)(p + d->pdisp);
        p += d->pdisp + *(int *)((char *)vbt + d->vdisp);
    }
    return p + d->mdisp;
}

static int same_type(const type_desc *a, const type_desc *b)
{
    return a == b || !strcmp(a->name, b->name);
}

/* _set_se_translator's function: turns a system exception into a C++
 * one by throwing it (cxx98.c) */
void (CDECL *crt_se_translator)(u32, void *);
void __attribute__((noreturn)) crt_throw_bad_cast(void);
void __attribute__((noreturn)) crt_throw_bad_typeid(const char *);
void __attribute__((noreturn)) crt_throw_non_rtti(const char *);

/* the exception being handled, for "throw;" */
static void *cur_obj;
static throw_info *cur_info;

static void __attribute__((noreturn)) resume(cxx_frame *f, u32 cont)
{
    u32 ebp = frame_ebp(f), esp = ((u32 *)f)[-1];
    __asm__ volatile("movl %0, %%fs:0\n\t"
                     "movl %1, %%ebp\n\t"
                     "movl %2, %%esp\n\t"
                     "jmp *%3"
                     : : "r"(f), "r"(ebp), "r"(esp), "r"(cont) : "memory");
    __builtin_unreachable();
}

/* found a catch: unwind everything above, build the catch object, run
 * the catch block, destroy the exception and continue after the try */
static void __attribute__((noreturn)) do_catch(xrecord *rec, cxx_frame *f, const func_info *fi,
                                              const try_block *tb, const handler_type *h,
                                              const catchable *ct)
{
    void *obj = NULL;
    throw_info *ti = NULL;
    if (rec->code == CXX_CODE && rec->nparams >= 3) {
        obj = (void *)rec->info[1];
        ti = (throw_info *)rec->info[2];
    }
    RtlUnwind(f, NULL, rec, NULL);
    if (ct && h->disp) {
        char *dst = (char *)frame_ebp(f) + h->disp;
        void *src = adjust(obj, &ct->disp);
        if (h->adj & 8)                             /* by reference */
            *(void **)dst = src;
        else if (ct->props & 1) {                   /* simple type */
            memcpy(dst, obj, (size_t)ct->size);
            if (ct->size == 4 && h->type && h->type->name[0] == '.' && h->type->name[1] == 'P')
                *(void **)dst = adjust(*(void **)obj, &ct->disp);
        } else if (ct->copy) {
            if (ct->props & 4)                      /* has virtual bases: (src, 1) */
                call_this2(ct->copy, dst, (u32)src, 1);
            else
                call_this1(ct->copy, dst, (u32)src);
        } else
            memcpy(dst, src, (size_t)ct->size);
    }
    unwind_to(f, fi, tb->low);
    if (tb->catch_high > tb->high)
        f->state = tb->high + 1;
    void *save_obj = cur_obj;
    throw_info *save_info = cur_info;
    cur_obj = obj;
    cur_info = ti;
    u32 cont = call_ebp(h->handler, frame_ebp(f));
    if (obj && ti && ti->dtor)
        call_this(ti->dtor, obj);
    cur_obj = save_obj;
    cur_info = save_info;
    resume(f, cont);
}

int CDECL cxx_frame_handler(xrecord *rec, cxx_frame *f, void *ctx, void *dc, const func_info *fi)
{
    if ((fi->magic & ~3u) != 0x19930520u)
        return 1;
    if (rec->flags & UNWINDING) {
        unwind_to(f, fi, -1);
        return 1;                                   /* ExceptionContinueSearch */
    }
    int cxx = rec->code == CXX_CODE && rec->nparams >= 3 && (rec->info[0] & ~3u) == 0x19930520u;
    throw_info *ti = cxx ? (throw_info *)rec->info[2] : NULL;
    int state = f->state;
    if (!cxx && rec->code != CXX_CODE && crt_se_translator)
        for (u32 i = 0; i < fi->ntry; i++)
            if (state >= fi->tries[i].low && state <= fi->tries[i].high) {
                /* a C++ exception thrown here comes back through this
                 * frame as one of ours; on return the handlers below see
                 * the system exception (catch (...) takes it) */
                void *xp[2] = { rec, ctx };
                crt_se_translator(rec->code, xp);
                break;
            }
    for (u32 i = 0; i < fi->ntry; i++) {
        const try_block *tb = &fi->tries[i];
        if (state < tb->low || state > tb->high)
            continue;
        for (int c = 0; c < tb->ncatch; c++) {
            const handler_type *h = &tb->catches[c];
            int any = !h->type || !h->type->name[0];
            if (any)
                do_catch(rec, f, fi, tb, h, NULL);
            if (!cxx || !ti || !ti->types)
                continue;
            for (int k = 0; k < ti->types->n; k++) {
                const catchable *ct = ti->types->t[k];
                if (!same_type(ct->type, h->type))
                    continue;
                if ((ct->props & 2) && !(h->adj & 8))
                    continue;                       /* by reference only */
                do_catch(rec, f, fi, tb, h, ct);
            }
        }
    }
    return 1;
}

/* the frame thunks enter with EAX = FuncInfo */
__asm__(".text\n\t"
        ".globl ___CxxFrameHandler\n"
        "___CxxFrameHandler:\n\t"
        "pushl %eax\n\t"
        "pushl 20(%esp)\n\t"
        "pushl 20(%esp)\n\t"
        "pushl 20(%esp)\n\t"
        "pushl 20(%esp)\n\t"
        "call _cxx_frame_handler\n\t"
        "addl $20, %esp\n\t"
        "ret\n\t"
        /* _EH_prolog: EAX = the frame's handler; builds the record above
         * and sets up EBP for the caller */
        ".globl __EH_prolog\n"
        "__EH_prolog:\n\t"
        "pushl $-1\n\t"
        "pushl %eax\n\t"
        "movl %fs:0, %eax\n\t"
        "pushl %eax\n\t"
        "movl 12(%esp), %eax\n\t"
        "movl %esp, %fs:0\n\t"
        "movl %ebp, 12(%esp)\n\t"
        "leal 12(%esp), %ebp\n\t"
        "pushl %eax\n\t"
        "ret\n\t");

void __stdcall _CxxThrowException(void *obj, void *info)
{
    if (!obj && !info) {                            /* throw; */
        obj = cur_obj;
        info = cur_info;
    }
    u32 a[3] = { 0x19930520, (u32)obj, (u32)info };
    RaiseException(CXX_CODE, 1 /* EXCEPTION_NONCONTINUABLE */, 3, a);
}

/* ------------------------------------------------------ setjmp/longjmp */

/* jmp_buf: EBP EBX EDI ESI ESP EIP, the FS:[0] record, the try level, a
 * cookie 'VC20', the unwind function and six words for it */
#define JB_COOKIE 0x56433230u
enum { JB_EBP, JB_EBX, JB_EDI, JB_ESI, JB_ESP, JB_EIP, JB_REG, JB_LEVEL, JB_COOKIE_, JB_UFN, JB_UDATA };

int CDECL setjmp3_rest(u32 *jb, int n, ...)
{
    va_list ap;
    va_start(ap, n);
    jb[JB_COOKIE_] = JB_COOKIE;
    jb[JB_UFN] = 0;
    jb[JB_LEVEL] = 0xFFFFFFFFu;
    if (n > 0)
        jb[JB_UFN] = va_arg(ap, u32);
    if (n > 1)
        jb[JB_LEVEL] = va_arg(ap, u32);
    for (int i = 2; i < n && i < 8; i++)
        jb[JB_UDATA + i - 2] = va_arg(ap, u32);
    va_end(ap);
    return 0;
}

__asm__(".text\n\t"
        ".globl __setjmp3\n"
        "__setjmp3:\n\t"
        "movl 4(%esp), %edx\n\t"
        "movl %ebp, 0(%edx)\n\t"
        "movl %ebx, 4(%edx)\n\t"
        "movl %edi, 8(%edx)\n\t"
        "movl %esi, 12(%edx)\n\t"
        "leal 4(%esp), %eax\n\t"
        "movl %eax, 16(%edx)\n\t"
        "movl (%esp), %eax\n\t"
        "movl %eax, 20(%edx)\n\t"
        "movl %fs:0, %eax\n\t"
        "movl %eax, 24(%edx)\n\t"
        "jmp _setjmp3_rest\n\t"
        ".globl __setjmp\n"
        "__setjmp:\n\t"
        "movl 4(%esp), %edx\n\t"
        "movl %ebp, 0(%edx)\n\t"
        "movl %ebx, 4(%edx)\n\t"
        "movl %edi, 8(%edx)\n\t"
        "movl %esi, 12(%edx)\n\t"
        "leal 4(%esp), %eax\n\t"
        "movl %eax, 16(%edx)\n\t"
        "movl (%esp), %eax\n\t"
        "movl %eax, 20(%edx)\n\t"
        "movl %fs:0, %eax\n\t"
        "movl %eax, 24(%edx)\n\t"
        "movl $-1, 28(%edx)\n\t"
        "movl $0, 32(%edx)\n\t"
        "xorl %eax, %eax\n\t"
        "ret\n\t");

/* a C++ frame's part of longjmp: destroy what the frame built after the
 * setjmp (UnwindData[0] is its FuncInfo) */
void __stdcall __CxxLongjmpUnwind(u32 *jb)
{
    cxx_frame *f = (cxx_frame *)jb[JB_REG];
    const func_info *fi = (const func_info *)jb[JB_UDATA];
    if (f && fi)
        unwind_to(f, fi, (int)jb[JB_LEVEL]);
}

/* a __try frame's part (_except_handler3 frames): run the __finally
 * blocks above the try level the setjmp saw */
void CDECL _local_unwind2(void *, int);
void __stdcall crt_seh_longjmp_unwind(u32 *jb)
{
    if (jb[JB_REG])
        _local_unwind2((void *)jb[JB_REG], (int)jb[JB_LEVEL]);
}

EXPORT void CDECL longjmp(u32 *jb, int val)
{
    u32 fs0;
    __asm__ volatile("movl %%fs:0, %0" : "=r"(fs0));
    if (jb[JB_REG] && jb[JB_REG] != fs0)
        RtlUnwind((void *)jb[JB_REG], NULL, NULL, NULL);
    if (jb[JB_COOKIE_] == JB_COOKIE && jb[JB_UFN])
        ((void(__stdcall *)(u32 *))jb[JB_UFN])(jb);
    __asm__ volatile("movl %0, %%edx\n\t"
                     "movl 4(%%edx), %%ebx\n\t"
                     "movl 8(%%edx), %%edi\n\t"
                     "movl 12(%%edx), %%esi\n\t"
                     "movl 0(%%edx), %%ebp\n\t"
                     "movl 16(%%edx), %%esp\n\t"
                     "jmp *20(%%edx)"
                     : : "r"(jb), "a"(val ? val : 1) : "memory");
    __builtin_unreachable();
}

/* ---------------------------------------------------------------- RTTI */

typedef struct { type_desc *type; u32 ncontained; pmd where; u32 attr; } base_desc;
typedef struct { u32 sig, attr, nbases; base_desc **bases; } hierarchy;
typedef struct { u32 sig, offset, cd_offset; type_desc *type; hierarchy *h; } obj_locator;

/* dynamic_cast: look the target up among the bases of the complete
 * object. Not checked: whether the base is public or ambiguous. */
EXPORT void *CDECL __RTDynamicCast(void *obj, long vfdelta, void *src, void *dst, int is_ref)
{
    (void)vfdelta;
    (void)src;
    if (!obj)
        return NULL;
    const obj_locator *col = (*(obj_locator ***)obj)[-1];
    char *full = (char *)obj - col->offset;
    if (col->cd_offset)
        full -= *(int *)((char *)obj - col->cd_offset);
    const hierarchy *h = col->h;
    for (u32 i = 0; i < h->nbases; i++) {
        const base_desc *b = h->bases[i];
        if (same_type(b->type, dst))
            return adjust(full, &b->where);
    }
    if (is_ref)
        crt_throw_bad_cast();
    return NULL;
}

EXPORT void *CDECL __RTtypeid(void *obj)
{
    if (!obj)
        crt_throw_bad_typeid("Attempted a typeid of NULL pointer!");
    const obj_locator *col = (*(obj_locator ***)obj)[-1];
    if (!col)
        crt_throw_non_rtti("Bad read pointer - no RTTI data!");
    return col->type;
}

EXPORT void *CDECL __RTCastToVoid(void *obj)
{
    if (!obj)
        return NULL;
    const obj_locator *col = (*(obj_locator ***)obj)[-1];
    return (char *)obj - col->offset;
}

/* ----------------------------------------------------- std::exception */

/* { vftable, what, the string is ours to free } */
typedef struct { const void *vft; const char *what; int owned; } exception_;

void *CDECL malloc(size_t);
void CDECL free(void *);

static void __attribute__((thiscall)) exc_dtor(exception_ *e)
{
    if (e->owned)
        free((void *)e->what);
    e->what = NULL;
    e->owned = 0;
}

static void *__attribute__((thiscall)) exc_vdtor(exception_ *e, u32 flags)
{
    exc_dtor(e);
    if (flags & 1)
        free(e);
    return e;
}

static const char *__attribute__((thiscall)) exc_what(const exception_ *e)
{
    return e->what ? e->what : "Unknown exception";
}

/* the vftable is cxx98.c's (with its RTTI locator before it, exported
 * as exception's); this one serves until cxx98.c's init fills that */
extern const void *crt_vft_exception[];
static const void *const exc_vft0[2] = { (void *)exc_vdtor, (void *)exc_what };
#define exc_vft (crt_vft_exception[0] ? (const void *)crt_vft_exception : (const void *)exc_vft0)

static void exc_set(exception_ *e, const char *s)
{
    e->vft = exc_vft;
    e->what = NULL;
    e->owned = 0;
    if (s) {
        char *c = malloc(strlen(s) + 1);
        if (c) {
            strcpy(c, s);
            e->what = c;
            e->owned = 1;
        }
    }
}

exception_ *__attribute__((thiscall)) crt_exc_ctor(exception_ *e) { exc_set(e, NULL); return e; }
exception_ *__attribute__((thiscall)) crt_exc_ctor_str(exception_ *e, const char *const *s)
{
    exc_set(e, *s);
    return e;
}
exception_ *__attribute__((thiscall)) crt_exc_copy(exception_ *e, const exception_ *o)
{
    exc_set(e, o->what);
    return e;
}
exception_ *__attribute__((thiscall)) crt_exc_assign(exception_ *e, const exception_ *o)
{
    if (e != o) {
        exc_dtor(e);
        exc_set(e, o->what);
    }
    return e;
}
void __attribute__((thiscall)) crt_exc_dtor(exception_ *e) { exc_dtor(e); }
const char *__attribute__((thiscall)) crt_exc_what(const exception_ *e) { return exc_what(e); }

__asm__(".section .drectve\n\t"
        ".ascii \" -export:__CxxFrameHandler\"\n\t"
        ".ascii \" -export:_EH_prolog\"\n\t"
        ".ascii \" -export:_setjmp3\"\n\t"
        ".ascii \" -export:_setjmp\"\n\t"
        ".ascii \" -export:_CxxThrowException=_CxxThrowException@8\"\n\t"
        ".ascii \" -export:__CxxLongjmpUnwind=__CxxLongjmpUnwind@4\"\n\t"
        ".ascii \" -export:_seh_longjmp_unwind=crt_seh_longjmp_unwind@4\"\n\t"
        ".ascii \" -export:_longjmpex=longjmp\"\n\t"
        ".ascii \" -export:\\\"??0exception@@QAE@XZ\\\"=crt_exc_ctor\"\n\t"
        ".ascii \" -export:\\\"??0exception@@QAE@ABQBD@Z\\\"=crt_exc_ctor_str\"\n\t"
        ".ascii \" -export:\\\"??0exception@@QAE@ABV0@@Z\\\"=crt_exc_copy\"\n\t"
        ".ascii \" -export:\\\"??4exception@@QAEAAV0@ABV0@@Z\\\"=crt_exc_assign\"\n\t"
        ".ascii \" -export:\\\"??1exception@@UAE@XZ\\\"=crt_exc_dtor\"\n\t"
        ".ascii \" -export:\\\"?what@exception@@UBEPBDXZ\\\"=crt_exc_what\"\n\t"
        ".text");
