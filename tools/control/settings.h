/* SPDX-License-Identifier: GPL-2.0-or-later
 * The control panel's settings, kept in the registry (SYSTEM.REG) where
 * Windows 98 keeps them, so programs and drivers find them there:
 *   display  HKLM\Config\0001\Display\Settings  Resolution="800,600",
 *            BitsPerPixel="16"
 *   mouse    HKCU\Control Panel\Mouse  MouseSpeed, DoubleClickSpeed,
 *            SwapMouseButtons (strings)
 *   sound    HKCU\Software\Microsoft\Multimedia\Sound Mapper  Playback
 *   devices  HKLM\Enum\<enumerator>\<device>\<instance> with Driver=
 * No user interface here: the code is shared by CONTROL.EXE and the host
 * unit tests. */
#ifndef CONTROL_SETTINGS_H
#define CONTROL_SETTINGS_H

struct cpl_display { int w, h, bpp; };
struct cpl_mouse { int speed, dblclick, swap; };   /* speed 0..2 as in Win98 */
struct cpl_dev {
    char id[96];                /* ROOT\*PNPB003\0000 */
    char desc[96];              /* DeviceDesc */
    char cls[32];               /* Class */
    char key[48];               /* driver key, MEDIA\0000 */
    char file[48];              /* the driver key's Driver= (the VxD) */
};

/* SYSTEM.REG in windir (with a trailing separator): 0 if it was missing
 * (an empty registry), 1 loaded, -1 lines not understood. */
int cpl_load(const char *windir);
int cpl_save(const char *windir);

void cpl_get_display(struct cpl_display *d);
void cpl_set_display(const struct cpl_display *d);
void cpl_get_mouse(struct cpl_mouse *m);
void cpl_set_mouse(const struct cpl_mouse *m);
/* Preferred playback device (a DeviceDesc), "" when not chosen */
void cpl_get_sound(char *desc, int cap);
void cpl_set_sound(const char *desc);
/* Installed devices (with a Driver= key), of one class or all (cls 0). */
int cpl_devices(struct cpl_dev *out, int max, const char *cls);

#endif
