/* SPDX-License-Identifier: GPL-2.0-or-later
 * The control panel's settings, kept in the registry (SYSTEM.DAT) where
 * Windows 98 keeps them, so programs and drivers find them there:
 *   display  HKLM\Config\0001\Display\Settings  Resolution="800,600",
 *            BitsPerPixel="16"
 *   mouse    HKCU\Control Panel\Mouse  MouseSpeed, DoubleClickSpeed,
 *            SwapMouseButtons (strings)
 *   sound    HKCU\Software\Microsoft\Multimedia\Sound Mapper  Playback
 *   devices  HKLM\Enum\<enumerator>\<device>\<instance> with Driver=
 *   language HKCU\Control Panel\International  Locale="00000419"
 *            HKCU\Keyboard Layout\Preload  "1"="00000409", "2"="00000419"
 *            HKCU\Keyboard Layout\Toggle  Hotkey="1" (see docs/NLS.md)
 *            HKLM\System\CurrentControlSet\Control\Nls\CodePage  ACP, OEMCP
 *   joystick HKLM\System\CurrentControlSet\Control\MediaResources\Joystick\
 *            <driver>\CurrentJoystickSettings  Joystick1Configuration
 *            (binary JOYREGHWCONFIG, common/joy.h)
 * No user interface here: the code is shared by CONTROL.EXE and the host
 * unit tests. */
#ifndef CONTROL_SETTINGS_H
#define CONTROL_SETTINGS_H

struct cpl_display { int w, h, bpp; };
struct cpl_mouse { int speed, dblclick, swap; };   /* speed 0..2 as in Win98 */
struct cpl_lang {
    int langid;                 /* interface language: 0x409 English, 0x419 Russian */
    int hotkey;                 /* layout switching: CPL_ALTSHIFT, CPL_CTRLSHIFT, CPL_NOKEY */
    int russian;                /* the Russian layout is in the Preload list */
    int acp, oemcp;             /* code pages (read only: cpl_set_lang sets them itself) */
};
enum { CPL_ALTSHIFT = 1, CPL_CTRLSHIFT = 2, CPL_NOKEY = 3 };
struct cpl_dev {
    char id[96];                /* ROOT\*PNPB003\0000 */
    char desc[96];              /* DeviceDesc */
    char cls[32];               /* Class */
    char key[48];               /* driver key, MEDIA\0000 */
    char file[48];              /* the driver key's Driver= (the VxD) */
};

/* The registry (common/regstore.h; windir has a trailing separator): 0 if
 * there was none (an empty registry), 1 loaded, -1 partly read. */
int cpl_load(const char *windir);
int cpl_save(const char *windir);

void cpl_get_display(struct cpl_display *d);
void cpl_set_display(const struct cpl_display *d);
void cpl_get_mouse(struct cpl_mouse *m);
void cpl_set_mouse(const struct cpl_mouse *m);
/* Preferred playback device (a DeviceDesc), "" when not chosen */
void cpl_get_sound(char *desc, int cap);
void cpl_set_sound(const char *desc);
/* The interface language and the keyboard layouts. Set keeps the other
 * layouts of the Preload list in their order (English when none is left)
 * and puts the Russian one last; Russian (language or layout) needs code
 * page 1251, so set makes ACP 1251 and OEMCP 866 when ACP is another one
 * and returns 1 then (0 otherwise). Programs read all of this when they
 * start. */
void cpl_get_lang(struct cpl_lang *l);
int cpl_set_lang(const struct cpl_lang *l);
/* Joystick n's configuration (n 1 or 2): get returns 0 when there is
 * none; set with c 0 removes it. */
struct joy_hwconfig;
int cpl_get_joy(int n, struct joy_hwconfig *c);
void cpl_set_joy(int n, const struct joy_hwconfig *c);
/* Installed devices (with a Driver= key), of one class or all (cls 0). */
int cpl_devices(struct cpl_dev *out, int max, const char *cls);

#endif
