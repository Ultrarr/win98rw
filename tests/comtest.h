/* comtest.h - what COMTEST.EXE and its server COMTDLL.DLL share: the class
 * and interface ids and the small interface the test object has.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef COMTEST_H
#define COMTEST_H
#include <objbase.h>

/* the class COMTDLL.DLL serves, its ProgID */
static const CLSID CLSID_ComTest = { 0xb0d5a7e1, 0x3c1f, 0x4e9a, { 0x9a, 0x1b, 0x77, 0xc0, 0xe4, 0xf1, 0xa0, 0x01 } };
#define COMTEST_PROGID "W98RW.ComTest.1"
/* a class key without InprocServer32 */
static const CLSID CLSID_ComNoServer = { 0xb0d5a7e1, 0x3c1f, 0x4e9a, { 0x9a, 0x1b, 0x77, 0xc0, 0xe4, 0xf1, 0xa0, 0x02 } };
/* InprocServer32 names a DLL that does not exist */
static const CLSID CLSID_ComNoDll = { 0xb0d5a7e1, 0x3c1f, 0x4e9a, { 0x9a, 0x1b, 0x77, 0xc0, 0xe4, 0xf1, 0xa0, 0x03 } };
/* InprocServer32 names a DLL without DllGetClassObject (W32TDLL.DLL) */
static const CLSID CLSID_ComNoEntry = { 0xb0d5a7e1, 0x3c1f, 0x4e9a, { 0x9a, 0x1b, 0x77, 0xc0, 0xe4, 0xf1, 0xa0, 0x04 } };
/* an old class that TreatAs points to CLSID_ComTest */
static const CLSID CLSID_ComOld = { 0xb0d5a7e1, 0x3c1f, 0x4e9a, { 0x9a, 0x1b, 0x77, 0xc0, 0xe4, 0xf1, 0xa0, 0x05 } };
/* not in the registry at all: COMTEST registers its own factory for it */
static const CLSID CLSID_ComLocal = { 0xb0d5a7e1, 0x3c1f, 0x4e9a, { 0x9a, 0x1b, 0x77, 0xc0, 0xe4, 0xf1, 0xa0, 0x06 } };

static const IID IID_IComTest = { 0xb0d5a7e1, 0x3c1f, 0x4e9a, { 0x9a, 0x1b, 0x77, 0xc0, 0xe4, 0xf1, 0xa1, 0x00 } };

typedef struct IComTest IComTest;
typedef struct IComTestVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(IComTest *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(IComTest *);
    ULONG (STDMETHODCALLTYPE *Release)(IComTest *);
    /* *r = a + b + the object's own number (the server's: 0, COMTEST's: 1000) */
    HRESULT (STDMETHODCALLTYPE *Add)(IComTest *, int a, int b, int *r);
} IComTestVtbl;
struct IComTest { const IComTestVtbl *lpVtbl; };

#endif
