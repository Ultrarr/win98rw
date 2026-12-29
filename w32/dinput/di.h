/* DINPUT.DLL and DINPUT8.DLL for win98rw (docs/directx/dinput.md): the
 * DirectInput objects, devices, and the keyboard, mouse and joystick
 * behind them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DI_H
#define DI_H
#define DIRECTINPUT_VERSION 0x0800
#define COBJMACROS
#include "../lib/com.h"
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

/* what a device knows of one of its objects */
struct objstate {
    int ofs;                        /* offset in the program's data, or -1 */
    UINT_PTR appdata;               /* DI8 action map data */
    LONG val;                       /* buttons 0 or 80h, axes their value */
    LONG lmin, lmax;                /* axes: DIPROP_RANGE */
    DWORD dead, sat;                /* axes: DIPROP_DEADZONE, DIPROP_SATURATION */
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
    int absaxis;                    /* DIPROP_AXISMODE */
    struct objstate *o;             /* one for each of k->obj */
    BYTE *state;                    /* what GetDeviceState gives, dsize bytes, while acquired */
    int moved;                      /* a relative axis in it is not 0 */
    int nohat;                      /* POVs of the format the device does not have: */
    WORD hat[8];                    /* their offsets, where the state has -1 */
    /* the buffer (DIPROP_BUFFERSIZE) */
    DIDEVICEOBJECTDATA *buf;
    DWORD bufsize, head, count;
    int overflow;
    /* cooperation */
    HWND hwnd;
    DWORD coop;
    int acquired, lost;
    HANDLE event, thread;           /* SetEventNotification's, and who sets it */
    DWORD thread_id;
    int notifying, running;         /* the thread shall go on; it has not ended */
    /* where the input comes from */
    u32 kseq;                       /* the kernel queue: the number of the event wanted next */
    const volatile u32 *next;       /* where that queue has its next event's; NULL: another source */
    LONG msum[3];                   /* mouse: running sums already taken */
    DWORD mbtn;
    DWORD jraw[8];                  /* joystick: last values from WINMM */
    int dropped;                    /* the device stopped answering: lose it */
};

/* main.c */
void put_name(void *d, const char *s, int wide);
HRESULT di_check_version(DWORD version, int is8);
ULONG di_release(struct di *d);

/* the callbacks of the ANSI and the Unicode methods differ only in what
 * their first parameter points to */
typedef BOOL (CALLBACK *enum_cb)(const void *item, void *ref);
typedef BOOL (CALLBACK *semantics_cb)(const void *inst, void *dev, DWORD flags, DWORD left, void *ref);

/* dev.c */
HRESULT dev_create(struct di *di, REFGUID guid, int wide, void **out);
HRESULT dev_create_uninit(int is8, REFIID iid, void **out);
const struct dikind *dev_kind(REFGUID guid);
int dev_kinds(const struct dikind **list, int max);
void di_input(struct didev *d, int obj, LONG value, DWORD ms, DWORD seq);   /* buttons: 0/80h, rel axes: delta */
void di_instance(const struct dikind *k, void *out, int wide, int is8, DWORD size);
HRESULT dev_set_format(struct didev *d, const DIDATAFORMAT *f);
HRESULT dev_set_prop(struct didev *d, REFGUID g, const DIPROPHEADER *h);
ULONG dev_release(void *iface);

/* kbm.c: the keyboard and the mouse */
extern const struct dikind kind_keyboard, kind_mouse;
#include "../lib/vendor.h"                  /* vendor(): the kernel's vendor API */
DWORD di_seq(void);                 /* the next sequence number for input made here */
void kbm_init(void);

/* joy.c: the game port joysticks (through WINMM) */
int joy_kinds(const struct dikind **list, int max);

/* action.c: DirectInput 8 action maps */
HRESULT dev_build_action_map(struct didev *d, DIACTIONFORMATA *af, DWORD flags);
HRESULT dev_set_action_map(struct didev *d, const DIACTIONFORMATA *af, DWORD flags);
HRESULT di_enum_semantics(struct di *di, DIACTIONFORMATA *af, void *cb, void *ref, DWORD flags, int wide);

#endif
