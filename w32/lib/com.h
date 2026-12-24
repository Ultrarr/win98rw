/* The COM server side of a DLL: its class factories, DllGetClassObject,
 * DllCanUnloadNow (com.c), and the classes in the registry (comreg.c).
 * The DLL lists its classes in com_classes and counts its live objects in
 * com_objects.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef COM_H
#define COM_H
#include <objbase.h>
#include "mini.h"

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
#endif
