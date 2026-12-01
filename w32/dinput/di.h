/* DINPUT.DLL and DINPUT8.DLL for win98rw (docs/directx/dinput.md): the
 * DirectInput objects, devices, and the keyboard, mouse and joystick
 * behind them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DI_H
#define DI_H
#define DIRECTINPUT_VERSION 0x0800
#define COBJMACROS
#include "../lib/mini.h"
#include <dinput.h>

/* A COM interface pointer of ours: the vtable and the object behind it,
 * so the ANSI and the Unicode interface of one object share the code. */
struct iface {
    const void *vt;
    void *obj;
};

/* the DirectInput object (IDirectInput 1/2/7 A and W, or 8 A and W) */
struct di {
    struct iface ia, iw;
    LONG ref;
    DWORD version;                  /* 0 until initialized */
    int is8;
};

/* a device object: one of the device's axes, buttons, keys or POVs */
struct diobj {
    const GUID *guid;               /* GUID_Key, GUID_XAxis ... */
    DWORD type;                     /* DIDFT_* | DIDFT_MAKEINSTANCE(n) */
    DWORD flags;                    /* DIDOI_* */
    WORD ofs;                       /* in the device's native data format */
    WORD scan;                      /* keys: the scan code (E0 keys E0xxh) */
    char name[24];
};

struct didev;

/* what a kind of device (keyboard, mouse, joystick n) brings */
struct dikind {
    const GUID *guid;               /* instance and product GUID */
    DWORD type7, type8;             /* dwDevType for DirectInput 3-7 and 8 */
    const char *name;
    WORD usage_page, usage;
    DWORD axes, buttons, povs;
    int nobj;
    const struct diobj *obj;
    int (*attached)(const struct dikind *k);
    HRESULT (*acquire)(struct didev *d);    /* the device's state taken */
    void (*unacquire)(struct didev *d);
    void (*poll)(struct didev *d);          /* new input -> di_input */
    int polled;                     /* needs Poll (joysticks) */
    int joy;                        /* joystick number + 1 */
};

/* an object's axis settings (DIPROP_RANGE, DEADZONE, SATURATION) */
struct axis {
    LONG lmin, lmax;
    DWORD dead, sat;
};

/* a device (IDirectInputDevice 1/2/7 A and W, or 8 A and W) */
struct didev {
    struct iface ia, iw;
    LONG ref;
    struct di *di;
    const struct dikind *k;         /* NULL until initialized */
    int is8;
    DWORD version;
    CRITICAL_SECTION cs;
    /* the program's data format */
    int fmt_set;
    DWORD dsize;
    int *ofs;                       /* per object: offset in the program's data, or -1 */
    UINT_PTR *appdata;              /* per object: DI8 action map data */
    int absaxis;                    /* DIPROP_AXISMODE */
    /* the state, per object: buttons 0 or 80h, axes their value; for
     * relative axes acc is the movement since the last GetDeviceState */
    LONG *val, *acc;
    struct axis *ax;
    /* the buffer (DIPROP_BUFFERSIZE) */
    DIDEVICEOBJECTDATA *buf;
    DWORD bufsize, head, count;
    int overflow;
    /* cooperation */
    HWND hwnd;
    DWORD coop;
    int acquired, lost;
    HANDLE event, thread;
    volatile int thread_stop;
    /* where the input comes from */
    u32 kseq;                       /* the kernel queue: next sequence number */
    LONG msum[3];                   /* mouse: running sums already taken */
    DWORD mbtn;
    int msrc;                       /* mouse: 1 kernel, 2 INT 33h (USER32), 0 none */
    DWORD jraw[8];                  /* joystick: last values from WINMM */
    int dropped;                    /* the device stopped answering: lose it */
};

/* main.c */
extern const GUID IID_IUnknown_;
extern LONG di_objects;
extern HINSTANCE di_module;
void wide_from(WCHAR *d, const char *s, unsigned n);
void ansi_from(char *d, const WCHAR *s, unsigned n);
int same_guid(const GUID *a, const GUID *b);
HRESULT di_check_version(DWORD version, int is8);
ULONG di_release(struct di *d);

/* dev.c */
HRESULT dev_create(struct di *di, REFGUID guid, int wide, void **out, int iface8);
HRESULT dev_create_uninit(int is8, REFIID iid, void **out);
const struct dikind *dev_kind(REFGUID guid);
int dev_kinds(const struct dikind **list, int max);
void di_input(struct didev *d, int obj, LONG value, DWORD ms, DWORD seq);   /* buttons: 0/80h, rel axes: delta */
void di_instance(const struct dikind *k, void *out, int wide, int is8, DWORD size);
extern const void *const dev_vtA[], *const dev_vtW[];
HRESULT dev_set_format(struct didev *d, const DIDATAFORMAT *f);
HRESULT dev_set_prop(struct didev *d, REFGUID g, const DIPROPHEADER *h);
ULONG dev_release(void *iface);

/* kbm.c: the keyboard and the mouse */
extern const struct dikind kind_keyboard, kind_mouse;
u32 kin(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, void *esi);  /* kernel vendor API, EAX */
DWORD di_seq(void);                 /* the next sequence number for input made here */
void kbm_init(void);

/* joy.c: the game port joysticks (through WINMM) */
int joy_kinds(const struct dikind **list, int max);
const struct dikind *joy_by_guid(REFGUID guid);

/* action.c: DirectInput 8 action maps */
HRESULT dev_build_action_map(struct didev *d, void *af, const void *user, DWORD flags, int wide);
HRESULT dev_set_action_map(struct didev *d, void *af, const void *user, DWORD flags, int wide);
HRESULT di_enum_semantics(struct di *di, const void *user, void *af, void *cb, void *ref, DWORD flags, int wide);

#endif
