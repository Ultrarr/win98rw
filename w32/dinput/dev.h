/* What the parts of a device share: dev.c (the object, its data format,
 * level and Acquire), data.c (input, state, buffer, notification) and
 * prop.c (what it says of itself, its properties).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DEV_H
#define DEV_H
#include "di.h"

#define DEV(p) ((struct didev *)((struct iface *)(p))->obj)

/* call, with the device to itself */
#define LOCKED(d, call) ({ \
    EnterCriticalSection(&(d)->cs); \
    HRESULT r_ = (call); \
    LeaveCriticalSection(&(d)->cs); \
    r_; })

static inline DWORD inst_of(DWORD t) { return DIDFT_GETINSTANCE(t); }

/* dev.c, with the device locked */
void dev_unacquire(struct didev *d);
int top_is_foreground(HWND h);

/* data.c, with the device locked */
LONG axis_scale(const struct objstate *a, LONG raw);
void empty_buffer(struct didev *d);
void state_begin(struct didev *d);              /* the state from what the objects are now */
void notify_start(struct didev *d);
void notify_stop(struct didev *d);
void notify_end(struct didev *d);               /* not locked: the thread is gone then */

/* the methods, for the tables in dev.c */
HRESULT WINAPI v_get_device_state(void *self, DWORD n, LPVOID data);
HRESULT WINAPI v_get_device_data(void *self, DWORD cb, LPDIDEVICEOBJECTDATA out, LPDWORD inout, DWORD f);
HRESULT WINAPI v_poll(void *self);
HRESULT WINAPI v_set_event_notification(void *self, HANDLE h);
HRESULT WINAPI v_get_capabilities(void *self, LPDIDEVCAPS c);
HRESULT WINAPI v_enum_objectsA(void *self, enum_cb cb, LPVOID ref, DWORD f);
HRESULT WINAPI v_enum_objectsW(void *self, enum_cb cb, LPVOID ref, DWORD f);
HRESULT WINAPI v_get_object_infoA(void *self, LPDIDEVICEOBJECTINSTANCEA o, DWORD obj, DWORD how);
HRESULT WINAPI v_get_object_infoW(void *self, LPDIDEVICEOBJECTINSTANCEW o, DWORD obj, DWORD how);
HRESULT WINAPI v_get_device_infoA(void *self, LPDIDEVICEINSTANCEA o);
HRESULT WINAPI v_get_device_infoW(void *self, LPDIDEVICEINSTANCEW o);
HRESULT WINAPI v_get_property(void *self, REFGUID g, LPDIPROPHEADER h);
HRESULT WINAPI v_set_property(void *self, REFGUID g, LPCDIPROPHEADER h);

#endif
