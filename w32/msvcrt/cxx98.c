/* MSVCRT.DLL for win98rw: the rest of the C++ support Windows 98's
 * MSVCRT.DLL has: the classes bad_cast, bad_typeid and __non_rtti_object
 * (thrown by dynamic_cast and typeid), the vftables and deleting
 * destructors of these and of exception, type_info's name, raw_name and
 * before, set_terminate/set_unexpected/unexpected, the standard
 * set_new_handler, _set_se_translator and the name undecorator
 * __unDName for the names RTTI uses.
 * Written from the Visual C++ language and run-time library reference
 * and the documented layout of its RTTI and exception data.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "crt.h"

#define THIS __attribute__((thiscall))

void *CDECL malloc(size_t);
void CDECL free(void *);
int CDECL strcmp(const char *, const char *);
char *CDECL strcpy(char *, const char *);
char *CDECL strcat(char *, const char *);
char *CDECL strchr(const char *, int);
char *CDECL strncpy(char *, const char *, size_t);
void __stdcall _CxxThrowException(void *, void *);

/* --------------------------------------------------------- the classes */

/* exception and the classes derived from it share its layout:
 * { vftable, what, the string is ours to free } (cxx.c) */
typedef struct { const void *vft; const char *what; int owned; } exception_;
exception_ *THIS crt_exc_ctor(exception_ *);
exception_ *THIS crt_exc_ctor_str(exception_ *, const char *const *);
exception_ *THIS crt_exc_copy(exception_ *, const exception_ *);
exception_ *THIS crt_exc_assign(exception_ *, const exception_ *);
void THIS crt_exc_dtor(exception_ *);
const char *THIS crt_exc_what(const exception_ *);

/* RTTI, as the compiler lays it out */
typedef struct { const void *vft; void *undecorated; char name[32]; } type_desc;
typedef struct { int mdisp, pdisp, vdisp; } pmd;
typedef struct { const type_desc *type; u32 ncontained; pmd where; u32 attr; } base_desc;
typedef struct { u32 sig, attr, nbases; const base_desc *const *bases; } hierarchy;
typedef struct { u32 sig, offset, cd_offset; const type_desc *type; const hierarchy *h; } obj_locator;

/* type_info's own vftable: the scalar deleting destructor */
static void *THIS ti_vdtor(type_desc *t, u32 flags)
{
    free(t->undecorated);
    t->undecorated = NULL;
    if (flags & 1)
        free(t);
    return t;
}
static const void *const ti_vft[1] = { (void *)ti_vdtor };

static type_desc td_exc = { ti_vft, NULL, ".?AVexception@@" };
static type_desc td_cast = { ti_vft, NULL, ".?AVbad_cast@@" };
static type_desc td_typeid = { ti_vft, NULL, ".?AVbad_typeid@@" };
static type_desc td_nonrtti = { ti_vft, NULL, ".?AV__non_rtti_object@@" };

static const base_desc bd_exc = { &td_exc, 0, { 0, -1, 0 }, 0 };
static const base_desc bd_cast = { &td_cast, 1, { 0, -1, 0 }, 0 };
static const base_desc bd_typeid = { &td_typeid, 1, { 0, -1, 0 }, 0 };
static const base_desc bd_nonrtti = { &td_nonrtti, 2, { 0, -1, 0 }, 0 };
static const base_desc *const bl_exc[] = { &bd_exc };
static const base_desc *const bl_cast[] = { &bd_cast, &bd_exc };
static const base_desc *const bl_typeid[] = { &bd_typeid, &bd_exc };
static const base_desc *const bl_nonrtti[] = { &bd_nonrtti, &bd_typeid, &bd_exc };
static const hierarchy h_exc = { 0, 0, 1, bl_exc };
static const hierarchy h_cast = { 0, 0, 2, bl_cast };
static const hierarchy h_typeid = { 0, 0, 2, bl_typeid };
static const hierarchy h_nonrtti = { 0, 0, 3, bl_nonrtti };
static const obj_locator col_exc = { 0, 0, 0, &td_exc, &h_exc };
static const obj_locator col_cast = { 0, 0, 0, &td_cast, &h_cast };
static const obj_locator col_typeid = { 0, 0, 0, &td_typeid, &h_typeid };
static const obj_locator col_nonrtti = { 0, 0, 0, &td_nonrtti, &h_nonrtti };

/* the deleting destructors: scalar (??_G: flags bit 0 = free) and vector
 * (??_E: bit 1 = an array new[] made, its count in the dword before) */
static void *THIS scalar_del(exception_ *e, u32 flags)
{
    crt_exc_dtor(e);
    if (flags & 1)
        free(e);
    return e;
}
static void *THIS vector_del(exception_ *e, u32 flags)
{
    if (!(flags & 2))
        return scalar_del(e, flags);
    int *count = (int *)e - 1;
    for (int i = *count - 1; i >= 0; i--)
        crt_exc_dtor(e + i);
    if (flags & 1)
        free(count);
    return count;
}

/* the vftables, each after its locator; filled at load (the compiler's
 * code reads the locator at vftable[-1]) */
__asm__(".data\n\t.align 4\n\t.globl _crt_vfts\n_crt_vfts:\n\t"
        ".long 0\n\t.globl _crt_vft_exception\n_crt_vft_exception:\n\t.long 0, 0\n\t"
        ".long 0\n\t.globl _crt_vft_bad_cast\n_crt_vft_bad_cast:\n\t.long 0, 0\n\t"
        ".long 0\n\t.globl _crt_vft_bad_typeid\n_crt_vft_bad_typeid:\n\t.long 0, 0\n\t"
        ".long 0\n\t.globl _crt_vft_non_rtti\n_crt_vft_non_rtti:\n\t.long 0, 0\n\t"
        ".text");
extern const void *crt_vft_exception[], *crt_vft_bad_cast[], *crt_vft_bad_typeid[], *crt_vft_non_rtti[];
extern const void *crt_vfts[12];

void crt_cxx98_init(void)
{
    static const obj_locator *const cols[4] = { &col_exc, &col_cast, &col_typeid, &col_nonrtti };
    for (int i = 0; i < 4; i++) {
        crt_vfts[i * 3] = cols[i];
        crt_vfts[i * 3 + 1] = (void *)vector_del;
        crt_vfts[i * 3 + 2] = (void *)crt_exc_what;
    }
}

static exception_ *with(exception_ *e, const void *vft) { e->vft = vft; return e; }

exception_ *THIS crt_bc_ctor(exception_ *e, const char *const *s) { return with(crt_exc_ctor_str(e, s), crt_vft_bad_cast); }
exception_ *THIS crt_bc_copy(exception_ *e, const exception_ *o) { return with(crt_exc_copy(e, o), crt_vft_bad_cast); }
exception_ *THIS crt_bt_ctor(exception_ *e, const char *s) { return with(crt_exc_ctor_str(e, &s), crt_vft_bad_typeid); }
exception_ *THIS crt_bt_copy(exception_ *e, const exception_ *o) { return with(crt_exc_copy(e, o), crt_vft_bad_typeid); }
exception_ *THIS crt_nr_ctor(exception_ *e, const char *s) { return with(crt_exc_ctor_str(e, &s), crt_vft_non_rtti); }
exception_ *THIS crt_nr_copy(exception_ *e, const exception_ *o) { return with(crt_exc_copy(e, o), crt_vft_non_rtti); }
void *THIS crt_exc_scalar_del(exception_ *e, u32 f) { return scalar_del(e, f); }
void *THIS crt_exc_vector_del(exception_ *e, u32 f) { return vector_del(e, f); }

/* ------------------------------------------------- throwing them */

typedef struct { u32 props; const type_desc *type; pmd disp; int size; void *copy; } catchable;
typedef struct { int n; const catchable *t[3]; } catchable_list;
typedef struct { u32 attr; void *dtor; void *fwd; const catchable_list *types; } throw_info;

static const catchable ct_exc = { 0, &td_exc, { 0, -1, 0 }, sizeof(exception_), (void *)crt_exc_copy };
static const catchable ct_cast = { 0, &td_cast, { 0, -1, 0 }, sizeof(exception_), (void *)crt_bc_copy };
static const catchable ct_typeid = { 0, &td_typeid, { 0, -1, 0 }, sizeof(exception_), (void *)crt_bt_copy };
static const catchable ct_nonrtti = { 0, &td_nonrtti, { 0, -1, 0 }, sizeof(exception_), (void *)crt_nr_copy };
static const catchable_list cl_cast = { 2, { &ct_cast, &ct_exc } };
static const catchable_list cl_typeid = { 2, { &ct_typeid, &ct_exc } };
static const catchable_list cl_nonrtti = { 3, { &ct_nonrtti, &ct_typeid, &ct_exc } };
static const throw_info ti_cast = { 0, (void *)crt_exc_dtor, NULL, &cl_cast };
static const throw_info ti_typeid = { 0, (void *)crt_exc_dtor, NULL, &cl_typeid };
static const throw_info ti_nonrtti = { 0, (void *)crt_exc_dtor, NULL, &cl_nonrtti };

void __attribute__((noreturn)) crt_throw_bad_cast(void)
{
    static const char m[] = "Bad dynamic_cast!";
    const char *s = m;
    exception_ e;
    crt_bc_ctor(&e, &s);
    _CxxThrowException(&e, (void *)&ti_cast);
    __builtin_unreachable();
}

void __attribute__((noreturn)) crt_throw_bad_typeid(const char *s)
{
    exception_ e;
    crt_bt_ctor(&e, s);
    _CxxThrowException(&e, (void *)&ti_typeid);
    __builtin_unreachable();
}

void __attribute__((noreturn)) crt_throw_non_rtti(const char *s)
{
    exception_ e;
    crt_nr_ctor(&e, s);
    _CxxThrowException(&e, (void *)&ti_nonrtti);
    __builtin_unreachable();
}

/* ------------------------------------------------ undecorating names */

/* a small undecorator for what RTTI and the C++ names of a program
 * need: classes, structs, unions and enums with their scopes, the basic
 * types and pointers or references to them, and for functions and data
 * the qualified name (with constructors and destructors). Anything it
 * does not know is left as the decorated name. */
struct und { const char *p; char *o, *end; int bad; };

static void put(struct und *u, const char *s)
{
    while (*s && u->o < u->end)
        *u->o++ = *s++;
    if (*s)
        u->bad = 1;
}

/* "name@scope@scope2@@" -> "scope2::scope::name" */
static void qualified(struct und *u)
{
    const char *parts[16];
    int len[16], n = 0;
    while (*u->p && *u->p != '@') {
        if (*u->p == '?' || (*u->p >= '0' && *u->p <= '9')) {
            u->bad = 1;                 /* templates, back references */
            return;
        }
        const char *at = strchr(u->p, '@');
        if (!at || n == 16) {
            u->bad = 1;
            return;
        }
        parts[n] = u->p;
        len[n++] = (int)(at - u->p);
        u->p = at + 1;
    }
    if (*u->p == '@')
        u->p++;
    for (int i = n - 1; i >= 0; i--) {
        char b[256];
        int l = len[i] < 255 ? len[i] : 255;
        memcpy(b, parts[i], (size_t)l);
        b[l] = 0;
        put(u, b);
        if (i)
            put(u, "::");
    }
}

static void type(struct und *u)
{
    static const char *const basic[] = {
        ['C'] = "signed char", ['D'] = "char", ['E'] = "unsigned char", ['F'] = "short",
        ['G'] = "unsigned short", ['H'] = "int", ['I'] = "unsigned int", ['J'] = "long",
        ['K'] = "unsigned long", ['M'] = "float", ['N'] = "double", ['O'] = "long double",
        ['X'] = "void",
    };
    char c = *u->p++;
    if (c >= 'C' && c <= 'X' && basic[(int)c]) {
        put(u, basic[(int)c]);
        return;
    }
    switch (c) {
    case '_':
        c = *u->p++;
        put(u, c == 'J' ? "__int64" : c == 'K' ? "unsigned __int64" : c == 'N' ? "bool" : "?");
        if (c != 'J' && c != 'K' && c != 'N')
            u->bad = 1;
        return;
    case 'V': put(u, "class "); qualified(u); return;
    case 'U': put(u, "struct "); qualified(u); return;
    case 'T': put(u, "union "); qualified(u); return;
    case 'W':
        if (*u->p)
            u->p++;                     /* the enum's size */
        put(u, "enum ");
        qualified(u);
        return;
    case 'P': case 'Q': case 'A': case 'R': {
        char cv = *u->p ? *u->p++ : 0;  /* A plain, B const, C volatile */
        if (cv == 'B' || cv == 'D')
            put(u, "const ");
        type(u);
        put(u, c == 'A' || c == 'R' ? " &" : " *");
        return;
    }
    default:
        u->bad = 1;
    }
}

static char *undecorate(char *out, size_t max, const char *m)
{
    struct und u = { m, out, out + max - 1, 0 };
    if (m[0] == '.')
        m++;
    u.p = m;
    if (m[0] == '?' && m[1] == 'A') {               /* a type: ".?AVname@@" */
        u.p += 2;
        type(&u);
    } else if (m[0] == '?') {                       /* a function or data */
        u.p++;
        if (u.p[0] == '?' && (u.p[1] == '0' || u.p[1] == '1')) {
            int dtor = u.p[1] == '1';
            u.p += 2;
            const char *cls = u.p, *at = strchr(cls, '@');
            qualified(&u);
            if (at && !u.bad) {
                char b[256];
                size_t l = (size_t)(at - cls) < 255 ? (size_t)(at - cls) : 255;
                memcpy(b, cls, l);
                b[l] = 0;
                put(&u, dtor ? "::~" : "::");
                put(&u, b);
            }
        } else if (u.p[0] == '?')
            u.bad = 1;                              /* operators */
        else
            qualified(&u);
    } else
        type(&u);
    if (u.bad || u.o == out) {
        strncpy(out, m, max - 1);
        out[max - 1] = 0;
        return out;
    }
    *u.o = 0;
    return out;
}

/* __unDName(buffer, decorated, size, malloc, free, flags): a buffer of
 * the given size, or one from the given malloc when it is NULL */
EXPORT char *CDECL __unDName(char *buf, const char *m, int n, void *(CDECL *alloc)(size_t),
                             void (CDECL *dealloc)(void *), u16 flags)
{
    char tmp[512];
    if (!m)
        return NULL;
    undecorate(tmp, sizeof tmp, m);
    if (!buf) {
        n = (int)strlen(tmp) + 1;
        buf = alloc ? alloc((size_t)n) : malloc((size_t)n);
        if (!buf)
            return NULL;
    }
    if (n <= 0)
        return NULL;
    strncpy(buf, tmp, (size_t)n - 1);
    buf[n - 1] = 0;
    return buf;
}

EXPORT char *CDECL __unDNameEx(char *buf, const char *m, int n, void *(CDECL *alloc)(size_t),
                               void (CDECL *dealloc)(void *), void *getparam, u16 flags)
{
    return __unDName(buf, m, n, alloc, dealloc, flags);
}

/* ---------------------------------------------------------- type_info */

const char *THIS crt_ti_name(type_desc *t)
{
    if (!t->undecorated) {
        char b[512];
        undecorate(b, sizeof b, t->name);
        char *c = malloc(strlen(b) + 1);
        if (!c)
            return t->name;
        strcpy(c, b);
        t->undecorated = c;
    }
    return t->undecorated;
}
const char *THIS crt_ti_raw_name(type_desc *t) { return t->name; }
int THIS crt_ti_before(type_desc *t, const type_desc *o) { return strcmp(t->name, o->name) < 0; }

/* ------------------------------------------------- handlers */

extern void (CDECL *crt_term_handler)(void);
extern void (CDECL *crt_se_translator)(u32, void *);
void CDECL crt_terminate(void);
static void (CDECL *unexp_handler)(void);
void (CDECL *crt_std_new_handler)(void);

void *CDECL crt_set_terminate(void (CDECL *f)(void))
{
    void *o = (void *)crt_term_handler;
    crt_term_handler = f;
    return o;
}
void *CDECL crt_set_unexpected(void (CDECL *f)(void))
{
    void *o = (void *)unexp_handler;
    unexp_handler = f;
    return o;
}
void CDECL crt_unexpected(void)
{
    if (unexp_handler)
        unexp_handler();
    crt_terminate();
}
/* std::set_new_handler: operator new calls it when memory runs out
 * (after _set_new_handler's, if any) */
void *CDECL crt_std_set_new_handler(void (CDECL *f)(void))
{
    void *o = (void *)crt_std_new_handler;
    crt_std_new_handler = f;
    return o;
}
/* one translator for the process (Windows 98's is per thread) */
void *CDECL crt_set_se_translator(void (CDECL *f)(u32, void *))
{
    void *o = (void *)crt_se_translator;
    crt_se_translator = f;
    return o;
}

__asm__(".section .drectve\n\t"
        ".ascii \" -export:\\\"??_7exception@@6B@\\\"=crt_vft_exception,DATA\"\n\t"
        ".ascii \" -export:\\\"??_7bad_cast@@6B@\\\"=crt_vft_bad_cast,DATA\"\n\t"
        ".ascii \" -export:\\\"??_7bad_typeid@@6B@\\\"=crt_vft_bad_typeid,DATA\"\n\t"
        ".ascii \" -export:\\\"??_7__non_rtti_object@@6B@\\\"=crt_vft_non_rtti,DATA\"\n\t"
        ".ascii \" -export:\\\"??_Eexception@@UAEPAXI@Z\\\"=crt_exc_vector_del\"\n\t"
        ".ascii \" -export:\\\"??_Gexception@@UAEPAXI@Z\\\"=crt_exc_scalar_del\"\n\t"
        ".ascii \" -export:\\\"??_Ebad_cast@@UAEPAXI@Z\\\"=crt_exc_vector_del\"\n\t"
        ".ascii \" -export:\\\"??_Gbad_cast@@UAEPAXI@Z\\\"=crt_exc_scalar_del\"\n\t"
        ".ascii \" -export:\\\"??_Ebad_typeid@@UAEPAXI@Z\\\"=crt_exc_vector_del\"\n\t"
        ".ascii \" -export:\\\"??_Gbad_typeid@@UAEPAXI@Z\\\"=crt_exc_scalar_del\"\n\t"
        ".ascii \" -export:\\\"??_E__non_rtti_object@@UAEPAXI@Z\\\"=crt_exc_vector_del\"\n\t"
        ".ascii \" -export:\\\"??_G__non_rtti_object@@UAEPAXI@Z\\\"=crt_exc_scalar_del\"\n\t"
        ".ascii \" -export:\\\"??0bad_cast@@QAE@ABQBD@Z\\\"=crt_bc_ctor\"\n\t"
        ".ascii \" -export:\\\"??0bad_cast@@QAE@ABV0@@Z\\\"=crt_bc_copy\"\n\t"
        ".ascii \" -export:\\\"??1bad_cast@@UAE@XZ\\\"=crt_exc_dtor\"\n\t"
        ".ascii \" -export:\\\"??4bad_cast@@QAEAAV0@ABV0@@Z\\\"=crt_exc_assign\"\n\t"
        ".ascii \" -export:\\\"??0bad_typeid@@QAE@PBD@Z\\\"=crt_bt_ctor\"\n\t"
        ".ascii \" -export:\\\"??0bad_typeid@@QAE@ABV0@@Z\\\"=crt_bt_copy\"\n\t"
        ".ascii \" -export:\\\"??1bad_typeid@@UAE@XZ\\\"=crt_exc_dtor\"\n\t"
        ".ascii \" -export:\\\"??4bad_typeid@@QAEAAV0@ABV0@@Z\\\"=crt_exc_assign\"\n\t"
        ".ascii \" -export:\\\"??0__non_rtti_object@@QAE@PBD@Z\\\"=crt_nr_ctor\"\n\t"
        ".ascii \" -export:\\\"??0__non_rtti_object@@QAE@ABV0@@Z\\\"=crt_nr_copy\"\n\t"
        ".ascii \" -export:\\\"??1__non_rtti_object@@UAE@XZ\\\"=crt_exc_dtor\"\n\t"
        ".ascii \" -export:\\\"??4__non_rtti_object@@QAEAAV0@ABV0@@Z\\\"=crt_exc_assign\"\n\t"
        ".ascii \" -export:\\\"?name@type_info@@QBEPBDXZ\\\"=crt_ti_name\"\n\t"
        ".ascii \" -export:\\\"?raw_name@type_info@@QBEPBDXZ\\\"=crt_ti_raw_name\"\n\t"
        ".ascii \" -export:\\\"?before@type_info@@QBEHABV1@@Z\\\"=crt_ti_before\"\n\t"
        ".ascii \" -export:\\\"?set_terminate@@YAP6AXXZP6AXXZ@Z\\\"=crt_set_terminate\"\n\t"
        ".ascii \" -export:\\\"?set_unexpected@@YAP6AXXZP6AXXZ@Z\\\"=crt_set_unexpected\"\n\t"
        ".ascii \" -export:\\\"?unexpected@@YAXXZ\\\"=crt_unexpected\"\n\t"
        ".ascii \" -export:\\\"?set_new_handler@@YAP6AXXZP6AXXZ@Z\\\"=crt_std_set_new_handler\"\n\t"
        ".ascii \" -export:\\\"?_set_se_translator@@YAP6AXIPAU_EXCEPTION_POINTERS@@@ZP6AXI0@Z@Z\\\"=crt_set_se_translator\"\n\t"
        ".text");
