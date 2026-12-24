/* The COM server side of a DLL: its class factories, DllGetClassObject,
 * DllCanUnloadNow (com.c), and the classes in the registry (comreg.c).
 * The DLL lists its classes in com_classes and counts its live objects in
 * com_objects.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef COM_H
#define COM_H
#include <objbase.h>
#include "mini.h"
#include "hold.h"

struct com_class {
    const void *const *vt;              /* com_factory_vt: a class is its own factory */
    const GUID *clsid;
    HRESULT (*create)(REFIID iid, void **out);
    const char *name;                   /* in the registry; NULL: com_register leaves it out */
    /* instead of create, for a class that can be part of an aggregate */
    HRESULT (*create_in)(const struct com_class *c, IUnknown *outer, REFIID iid, void **out);
};
extern const void *const com_factory_vt[];
#define COM_CLASS(id, make, ...) { .vt = com_factory_vt, .clsid = id, .create = make, __VA_ARGS__ }

/* in the DLL */
extern const struct com_class com_classes[];
extern const unsigned com_nclasses;

extern LONG com_objects;                /* live objects, factories and server locks */
static inline void com_add(void) { InterlockedIncrement(&com_objects); }
static inline void com_del(void) { InterlockedDecrement(&com_objects); }

static inline int same_guid(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }
int is_unknown(const GUID *iid);        /* IID_IUnknown */
extern const GUID com_iid_factory;      /* IID_IClassFactory */

/* comreg.c, for DllRegisterServer and DllUnregisterServer: the classes
 * under HKCR\CLSID, served by this DLL ("Both" threading) */
HRESULT com_register(void);
HRESULT com_unregister(void);

/* ------------------------------------------------ writing an object */

/* An object is a structure that starts with its main interface and has a
 * count, ref; its other interfaces are further fields. */

/* the object an interface pointer belongs to: its field in the structure */
#define OBJ(type, field, p) ((type *)((char *)(p) - __builtin_offsetof(type, field)))

/* QueryInterface by a list that ends with { NULL, 0 }; IUnknown is the
 * main interface */
struct com_if {
    const GUID *iid;
    unsigned at;                        /* offsetof the interface */
};
HRESULT com_query(void *obj, LONG *ref, const struct com_if *ifs, const GUID *iid, void **out);

/* fn_addref and fn_release of the main interface IFACE: the last release
 * calls fn_end(object) and frees it */
#define COM_COUNT(fn, IFACE, type)                                                                          \
    static ULONG WINAPI fn##_addref(IFACE *t) { return (ULONG)InterlockedIncrement(&((type *)t)->ref); }    \
    static ULONG WINAPI fn##_release(IFACE *t)                                                              \
    {                                                                                                       \
        type *o = (type *)t;                                                                                \
        LONG r = InterlockedDecrement(&o->ref);                                                             \
        if (!r) {                                                                                           \
            fn##_end(o);                                                                                    \
            mem_free(o);                                                                                    \
            com_del();                                                                                      \
        }                                                                                                   \
        return (ULONG)r;                                                                                    \
    }
/* the same and fn_qi, by the list fn_ifs */
#define COM_OBJECT(fn, IFACE, type)                                                                         \
    static HRESULT WINAPI fn##_qi(IFACE *t, REFIID iid, void **out)                                         \
    {                                                                                                       \
        return com_query(t, &((type *)t)->ref, fn##_ifs, iid, out);                                         \
    }                                                                                                       \
    COM_COUNT(fn, IFACE, type)
/* fn_qi, fn_addref and fn_release of the interface IFACE in the field of
 * an object whose main interface has main_qi and so on */
#define COM_FACE(fn, IFACE, main, type, field)                                                              \
    static HRESULT WINAPI fn##_qi(IFACE *t, REFIID iid, void **out)                                         \
    {                                                                                                       \
        return main##_qi((void *)OBJ(type, field, t), iid, out);                                            \
    }                                                                                                       \
    static ULONG WINAPI fn##_addref(IFACE *t) { return main##_addref((void *)OBJ(type, field, t)); }        \
    static ULONG WINAPI fn##_release(IFACE *t) { return main##_release((void *)OBJ(type, field, t)); }
/* a method that only gives a value: E_POINTER without a place for it */
#define COM_GET(fn, IFACE, T, value)                                                                        \
    static HRESULT WINAPI fn(IFACE *t, T *out)                                                              \
    {                                                                                                       \
        if (!out)                                                                                           \
            return E_POINTER;                                                                               \
        *out = value;                                                                                       \
        return S_OK;                                                                                        \
    }

/* *slot = p, counted: the old one is released */
void com_set(void *slot, void *p);
void *com_ref(void *p);                 /* AddRef (NULL: nothing); p */
void com_drop(void *p);                 /* Release (NULL: nothing) */
#endif
