/* SPDX-License-Identifier: GPL-2.0-or-later
 * The control panel's settings, kept in the registry (SYSTEM.DAT) where
 * Windows 98 keeps them, so programs and drivers find them there:
 *   display  HKLM\Config\0001\Display\Settings  Resolution="800,600",
 *            BitsPerPixel="16"
 *   desktop  HKCU\Control Panel\Desktop  Wallpaper (a .BMP, "(None)"),
 *            TileWallpaper "1", WallpaperStyle "2" (stretched);
 *            HKCU\Control Panel\Colors  Background="0 128 128"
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
 *   win98rw  HKLM\Software\win98rw\Settings  <name>="<value>": the switches
 *            of the kernel and the DLLs, the same as SET W98RW_<name>=<value>
 *            (a SET wins); the table cpl_opts (docs/SETTINGS.md)
 * No user interface here: the code is shared by CONTROL.EXE and the host
 * unit tests. */
#ifndef CONTROL_SETTINGS_H
#define CONTROL_SETTINGS_H

struct cpl_display { int w, h, bpp; };
struct cpl_desktop {
    char wallpaper[260];        /* "" for none */
    int style;                  /* CPL_WP_CENTER, CPL_WP_TILE, CPL_WP_STRETCH */
    unsigned long color;        /* the background colour, 0x00BBGGRR (a COLORREF) */
};
enum { CPL_WP_CENTER, CPL_WP_TILE, CPL_WP_STRETCH };
struct cpl_mouse { int speed, dblclick, swap; };   /* speed 0..2 as in Win98 */
struct cpl_lang {
    int langid;                 /* interface language: 0x409 English, 0x419 Russian */
    int hotkey;                 /* layout switching: CPL_ALTSHIFT, CPL_CTRLSHIFT, CPL_NOKEY */
    int russian;                /* the Russian layout is in the Preload list */
    int acp, oemcp;             /* code pages (read only: cpl_set_lang sets them itself) */
};
enum { CPL_ALTSHIFT = 1, CPL_CTRLSHIFT = 2, CPL_NOKEY = 3 };
struct cpl_dev {
    char id[200];               /* ROOT\*PNPB003\0000 */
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
/* The wallpaper and the background colour (teal, Windows 98's, when the
 * registry has none) */
void cpl_get_desktop(struct cpl_desktop *d);
void cpl_set_desktop(const struct cpl_desktop *d);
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
/* Every device of HKLM\Enum, with a driver or not (the device manager) */
int cpl_all_devices(struct cpl_dev *out, int max);
/* A string value of a class key (MEDIA) below Services\Class, or 0; name
 * "" is the key's default value, the class's description */
const char *cpl_class_value(const char *cls, const char *name);
/* The device manager. A device is disabled when CSConfigFlags of
 * HKCC\Enum\<id> (or ConfigFlags of its HKLM\Enum key) has
 * bit 0; set_dev_disabled writes CSConfigFlags (and clears both when off).
 * new_device makes an HKLM\Enum key with a DeviceDesc (the test);
 * remove_device_keys deletes the Enum key and the profile's flags. */
int cpl_dev_disabled(const char *id);
const char *cpl_hardware_id(const char *id);
const char *cpl_profile(void);
int cpl_set_dev_disabled(const char *id, int on);
int cpl_new_device(const char *id, const char *desc);
int cpl_remove_device_keys(const char *id);
/* The driver files a driver key names (Driver, DevLoader, NTMPDriver,
 * Drivers\<type>\<file> ...), separated by ", " */
void cpl_driver_files(const char *key, char *out, int cap);
/* A string value of a driver key (MEDIA\0000) below Services\Class, or 0 */
const char *cpl_driver_value(const char *key, const char *name);


/* win98rw's own switches (the page "win98rw Settings", docs/SETTINGS.md).
 * One row per switch: the value name (W98RW_<name> as a SET variable),
 * what it is, and its string resources: str the name, str + 1 the help
 * line, str + 2 the choices' labels separated by '|' (cplres.h S_OPT_*). */
enum { OPT_CHOICE, OPT_NUMBER, OPT_TEXT };
enum { OPT_GENERAL, OPT_ADVANCED, OPT_NGROUPS };
struct cpl_opt {
    const char *name;           /* value name; SET W98RW_<name> overrides it */
    unsigned char kind;         /* OPT_* */
    unsigned char group;        /* OPT_GENERAL or OPT_ADVANCED (logs, test switches) */
    unsigned char boot;         /* 1: restart win98rw or its desktop, 0: restart the program */
    const char *values;         /* OPT_CHOICE: the values, '|' between them */
    int def;                    /* OPT_CHOICE: the default's index; OPT_NUMBER: the default */
    int lo, hi;                 /* OPT_NUMBER: the range */
    int str;                    /* S_OPT_* */
};
extern const struct cpl_opt cpl_opts[];
extern const int cpl_nopts;
#define CPL_OPT_KEY "HKLM\\Software\\win98rw\\Settings"

const struct cpl_opt *cpl_opt_find(const char *name);
/* The stored value (a DWORD as decimal): 0 when none (the default). */
int cpl_get_opt(const char *name, char *out, int cap);
/* NULL or "" removes the value: the switch goes back to its default. */
void cpl_set_opt(const char *name, const char *value);
/* The index of value among the choices ('|'-separated, any case), -1 if
 * it is none of them; value 0 or "" gives the default. */
int cpl_opt_choice(const struct cpl_opt *o, const char *value);
/* Item i of a '|'-separated list, copied to out; 0 if there is none. */
int cpl_list_item(const char *list, int i, char *out, int cap);
/* Choice i's value, copied to out (cap bytes); "" if there is none. */
void cpl_opt_value(const struct cpl_opt *o, int i, char *out, int cap);

#endif
