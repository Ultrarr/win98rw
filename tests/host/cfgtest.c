/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host unit tests for the registry (common/reg.c), the INI editor
 * (common/ini.c) and the driver installer (tools/drvinst): run by
 * "make hosttest" with the host compiler.
 *   cfgtest <scratch-dir> <TESTDRV.INF> <TESTVXD.VXD> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/reg.h"
#include "../../common/ini.h"
#include "../../tools/drvinst/install.h"
#include "../../tools/control/settings.h"

static int fails;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int streq(const char *a, const char *b) { return a && b && !strcmp(a, b); }

static void test_reg(void)
{
    reg_clear();
    struct rkey *k = reg_open_path("HKLM\\Software\\Test", 1);
    CHECK(k);
    CHECK(reg_open_path("HKEY_LOCAL_MACHINE\\software\\TEST", 0) == k);
    CHECK(reg_set_str(k, "S", "a \"quoted\" \\ string") == 0);
    CHECK(reg_set_dword(k, "D", 0x12345678) == 0);
    unsigned char bin[40];
    for (int i = 0; i < 40; i++)
        bin[i] = (unsigned char)i;
    CHECK(reg_set(k, "B", REG_BINARY, bin, 40) == 0);
    CHECK(reg_set(k, "M", REG_MULTI_SZ, "one\0two\0", 9) == 0);
    CHECK(reg_set_str(k, 0, "default") == 0);
    CHECK(reg_open_path("HKCU\\Control Panel\\Mouse", 1) != 0);
    reg_set_str(reg_open_path("HKCU\\Control Panel\\Mouse", 0), "MouseSpeed", "1");
    CHECK(reg_open_path("HKEY_USERS\\.DEFAULT\\Control Panel\\Mouse", 0) != 0);
    char path[200];
    reg_key_path(k, path, sizeof path);
    CHECK(streq(path, "HKEY_LOCAL_MACHINE\\Software\\Test"));

    uint32_t n = reg_save(0, 0);
    char *text = malloc(n + 1);
    CHECK(reg_save(text, n + 1) == n);
    reg_clear();
    CHECK(reg_load(text, n) == 0);
    k = reg_open_path("HKLM\\Software\\Test", 0);
    CHECK(streq(reg_str(k, "S"), "a \"quoted\" \\ string"));
    CHECK(streq(reg_str(k, ""), "default"));
    struct rval *v = reg_value(k, "D");
    CHECK(v && v->type == REG_DWORD && v->len == 4 && v->data[0] == 0x78 && v->data[3] == 0x12);
    v = reg_value(k, "B");
    CHECK(v && v->type == REG_BINARY && v->len == 40 && v->data[39] == 39);
    v = reg_value(k, "M");
    CHECK(v && v->type == REG_MULTI_SZ && v->len == 9 && !memcmp(v->data, "one\0two\0", 9));
    CHECK(streq(reg_str(reg_open_path("HKCU\\Control Panel\\Mouse", 0), "MouseSpeed"), "1"));
    /* a second save gives the same text */
    char *again = malloc(n + 1);
    CHECK(reg_save(again, n + 1) == n && !memcmp(text, again, n));
    free(text);
    free(again);

    const char *edits = "REGEDIT4\n\n[HKEY_LOCAL_MACHINE\\Software\\Test]\n\"S\"=-\n"
                        "\"H\"=hex(2):25,31,31,25,\\\n  00\n[-HKEY_CURRENT_USER\\Control Panel]\n";
    CHECK(reg_load(edits, (uint32_t)strlen(edits)) == 0);
    CHECK(!reg_value(k, "S"));
    v = reg_value(k, "H");
    CHECK(v && v->type == REG_EXPAND_SZ && v->len == 5 && streq((char *)v->data, "%11%"));
    CHECK(!reg_open_path("HKCU\\Control Panel", 0));
    CHECK(reg_open_path("HKCU", 0) != 0);
    CHECK(reg_delete_key(k) == 0 && !reg_open_path("HKLM\\Software\\Test", 0));
}

static void test_ini(void)
{
    const char *sys = "[boot]\r\nshell=explorer.exe\r\n\r\n[386Enh]\r\ndevice=a.vxd\r\n"
                      "device = b.vxd\r\n; device=c.vxd\r\nTestKey=1\r\n\r\n[Other]\r\nx=1\r\n";
    uint32_t n;
    char *t = ini_update(sys, (uint32_t)strlen(sys), "386Enh", 0, "device=c.vxd", &n);
    CHECK(t && strstr(t, "device = b.vxd\r\n; device=c.vxd\r\nTestKey=1\r\ndevice=c.vxd\r\n\r\n[Other]"));
    char *t2 = ini_update(t, n, "386enh", 0, "DEVICE=C.VXD", &n);     /* already there */
    CHECK(t2 && !strcmp(t, t2));
    free(t2);
    t2 = ini_update(t, n, "386Enh", "TestKey=*", "TestKey=4321", &n);
    CHECK(t2 && strstr(t2, "TestKey=4321") && !strstr(t2, "TestKey=1"));
    free(t);
    t = ini_update(t2, n, "386Enh", "device=a.vxd", 0, &n);
    CHECK(t && !strstr(t, "device=a.vxd") && strstr(t, "device = b.vxd"));
    free(t2);
    t2 = ini_update(t, n, "New", 0, "k=v", &n);
    CHECK(t2 && strstr(t2, "x=1\r\n[New]\r\nk=v\r\n"));

    /* lookups on the prepared text */
    char *b = malloc(n + 1);
    memcpy(b, t2, n + 1);
    ini_prepare(b, n);
    const char *d = ini_get(b, n, "386ENH", "device", 0);
    CHECK(streq(d, "b.vxd"));
    d = ini_get(b, n, "386Enh", "device", d);
    CHECK(streq(d, "c.vxd"));
    CHECK(!ini_get(b, n, "386Enh", "device", d));
    d = ini_get(b, n, "386Enh", "device", 0);
    CHECK(streq(ini_next(b, n, "DEVICE", d), "c.vxd"));
    CHECK(!ini_next(b, n, "device", ini_next(b, n, "device", d)));
    CHECK(streq(ini_get(b, n, "386Enh", "TestKey", 0), "4321"));
    CHECK(streq(ini_get(b, n, "boot", "shell", 0), "explorer.exe"));
    CHECK(!ini_get(b, n, "boot", "x", 0));
    free(b);
    free(t);
    free(t2);
    t = ini_update("", 0, "386Enh", 0, "TestKey=4321", &n);
    CHECK(t && streq(t, "[386Enh]\r\nTestKey=4321\r\n"));
    free(t);
}

static void test_install(const char *dir, const char *inf_src, const char *vxd)
{
    char win[300], src[300], p[400];
    snprintf(win, sizeof win, "%s/win/", dir);
    snprintf(src, sizeof src, "%s/src/", dir);
    snprintf(p, sizeof p, "rm -rf '%s' '%s' && mkdir -p '%s' '%s' && cp '%s' '%sTESTDRV.INF' && cp '%s' '%sTESTVXD.VXD'",
             win, src, win, src, inf_src, src, vxd, src);
    CHECK(system(p) == 0);
    snprintf(p, sizeof p, "%sSYSTEM.INI", win);
    const char *ini = "[boot]\r\nshell=w98shell.exe\r\n\r\n[386Enh]\r\nOldKey=7\r\n";
    drv_write_file(p, ini, (unsigned long)strlen(ini));
    snprintf(p, sizeof p, "%sSYSTEM.REG", win);
    const char *old = "REGEDIT4\r\n\r\n[HKEY_LOCAL_MACHINE\\Software\\win98rw\\Old\\Sub]\r\n\"x\"=\"1\"\r\n"
                      "[HKEY_LOCAL_MACHINE\\Software\\win98rw\\Test]\r\n\"Gone\"=\"y\"\r\n";
    drv_write_file(p, old, (unsigned long)strlen(old));

    struct drv_ctx c;
    memset(&c, 0, sizeof c);
    c.windir = win;
    c.quiet = 1;
    snprintf(p, sizeof p, "%sTESTDRV.INF", src);
    struct inf *inf = drv_open(&c, p);
    CHECK(inf);
    if (!inf)
        return;
    int n;
    struct drv_model *m = drv_models(inf, &n);
    CHECK(n == 2);
    CHECK(!drv_find(m, n, 0));
    const struct drv_model *sb = drv_find(m, n, "*pnpb003");
    CHECK(sb && streq(sb->desc, "win98rw test sound device") && streq(sb->section, "TestSB"));
    const struct drv_model *o = drv_find(m, n, "*W98RW01");
    CHECK(o && streq(o->desc, "win98rw test device, second"));
    char key[100];
    CHECK(drv_install(&c, sb, "*PNPB003", key, sizeof key) == 0);
    CHECK(streq(key, "MEDIA\\0000"));
    CHECK(c.copied == 1 && c.missing == 0);
    CHECK(drv_install(&c, o, "ROOT\\W98RW0001", key, sizeof key) == 0);
    CHECK(streq(key, "MEDIA\\0001"));
    /* again: the same driver key is used */
    CHECK(drv_install(&c, sb, "*PNPB003", key, sizeof key) == 0);
    CHECK(streq(key, "MEDIA\\0000"));
    /* a section that is not for a device */
    CHECK(drv_install_section(&c, "DefaultInstall") == 0);
    CHECK(drv_install_section(&c, "NoSuchSection") != 0);
    free(m);
    inf_free(inf);

    /* one registry: SYSTEM.REG was imported into SYSTEM.DAT and removed */
    FILE *fp;
    snprintf(p, sizeof p, "%sSYSTEM.REG", win);
    CHECK(!(fp = fopen(p, "rb")));
    if (fp)
        fclose(fp);
    snprintf(p, sizeof p, "%sSYSTEM.DAT", win);
    CHECK((fp = fopen(p, "rb")) != NULL);
    if (fp)
        fclose(fp);
    CHECK(drv_reg_load(win) == 1);
    struct rkey *e = reg_open_path("HKLM\\Enum\\ROOT\\*PNPB003\\0000", 0);
    CHECK(streq(reg_str(e, "Driver"), "MEDIA\\0000"));
    CHECK(streq(reg_str(e, "Class"), "MEDIA"));
    CHECK(streq(reg_str(e, "DeviceDesc"), "win98rw test sound device"));
    struct rkey *d = reg_open_path("HKLM\\System\\CurrentControlSet\\Services\\Class\\MEDIA\\0000", 0);
    CHECK(streq(reg_str(d, "Driver"), "testvxd.vxd"));
    CHECK(streq(reg_str(d, "DevLoader"), "mmdevldr.vxd"));
    CHECK(streq(reg_str(d, "InfPath"), "OEM0.INF"));
    CHECK(streq(reg_str(d, "NoClobber"), "first"));
    struct rval *v = reg_value(d, "TestBytes");
    CHECK(v && v->type == REG_BINARY && v->len == 4 && v->data[0] == 4 && v->data[3] == 1);
    CHECK(streq(reg_str(reg_open(d, "Drivers\\wave\\testvxd.drv", 0), "Description"), "win98rw test sound device"));
    struct rkey *t = reg_open_path("HKLM\\Software\\win98rw\\Test", 0);
    CHECK(streq(reg_str(t, "Value"), "Hello from TESTDRV.INF"));
    v = reg_value(t, "Number");
    CHECK(v && v->type == REG_DWORD && v->data[0] == 0xD2 && v->data[1] == 4);
    char want[300];
    snprintf(want, sizeof want, "%sSYSTEM\\testvxd.vxd", win);
    CHECK(streq(reg_str(t, "Path"), want));
    v = reg_value(t, "List");
    CHECK(v && v->type == REG_MULTI_SZ && v->len == 9);
    d = reg_open_path("HKLM\\System\\CurrentControlSet\\Services\\Class\\MEDIA\\0001", 0);
    CHECK(d && streq(reg_str(d, "Driver"), "testvxd.vxd"));
    CHECK(!reg_open_path("HKLM\\Software\\win98rw\\Old", 0) && reg_open_path("HKLM\\Software\\win98rw", 0));
    CHECK(!reg_value(t, "Gone") && reg_value(t, "Value"));
    CHECK(streq(reg_str(reg_open_path("HKLM\\Enum\\ROOT\\W98RW0001\\0000", 0), "Driver"), "MEDIA\\0001"));
    CHECK(streq(reg_str(reg_open_path("HKLM\\Software\\win98rw\\Section", 0), "Value"), "default"));
    CHECK(streq(reg_str(reg_open_path("HKCR\\CLSID\\{B0D5A7E1-3C1F-4E9A-9A1B-77C0E4F1A0FF}\\InprocServer32", 0), ""),
                "section.dll"));

    unsigned long len;
    snprintf(p, sizeof p, "%sSYSTEM/testvxd.vxd", win);
    char *f = drv_read_file(p, &len);
    CHECK(f && len > 0);
    free(f);
    snprintf(p, sizeof p, "%sINF/OEM0.INF", win);
    f = drv_read_file(p, &len);
    CHECK(f && strstr(f, "TESTDRV.INF"));
    free(f);
    snprintf(p, sizeof p, "%sINF/OEM1.INF", win);
    CHECK(!drv_read_file(p, &len));
    snprintf(p, sizeof p, "%sSYSTEM.INI", win);
    f = drv_read_file(p, &len);
    CHECK(f && strstr(f, "[386Enh]\r\nTestKey=4321\r\n") && !strstr(f, "OldKey") && strstr(f, "shell=w98shell.exe"));
    free(f);
}

/* the control panel's settings on the registry test_install left */
static void test_settings(const char *dir)
{
    char win[300];
    snprintf(win, sizeof win, "%s/win/", dir);
    CHECK(cpl_load(win) == 1);
    struct cpl_display d;
    cpl_get_display(&d);
    CHECK(d.w == 640 && d.h == 480 && d.bpp == 8);
    struct cpl_mouse m;
    cpl_get_mouse(&m);
    CHECK(m.speed == 1 && m.dblclick == 500 && !m.swap);
    char snd[96];
    cpl_get_sound(snd, sizeof snd);
    CHECK(!snd[0]);
    struct cpl_dev dv[8];
    int n = cpl_devices(dv, 8, "media");
    CHECK(n == 2);
    CHECK(n >= 1 && streq(dv[0].id, "ROOT\\*PNPB003\\0000") && streq(dv[0].file, "testvxd.vxd") &&
          streq(dv[0].key, "MEDIA\\0000") && streq(dv[0].desc, "win98rw test sound device"));
    CHECK(cpl_devices(dv, 8, "Display") == 0 && cpl_devices(dv, 8, 0) == 2 && cpl_devices(dv, 1, 0) == 1);

    d.w = 800; d.h = 600; d.bpp = 16;
    cpl_set_display(&d);
    m.speed = 2; m.dblclick = 350; m.swap = 1;
    cpl_set_mouse(&m);
    cpl_set_sound("win98rw test sound device");
    CHECK(cpl_save(win) == 0);
    CHECK(cpl_load(win) == 1);
    cpl_get_display(&d);
    CHECK(d.w == 800 && d.h == 600 && d.bpp == 16);
    CHECK(streq(reg_str(reg_open_path("HKEY_LOCAL_MACHINE\\Config\\0001\\Display\\Settings", 0), "Resolution"), "800,600"));
    cpl_get_mouse(&m);
    CHECK(m.speed == 2 && m.dblclick == 350 && m.swap);
    CHECK(streq(reg_str(reg_open_path("HKEY_USERS\\.DEFAULT\\Control Panel\\Mouse", 0), "MouseThreshold2"), "12"));
    cpl_get_sound(snd, sizeof snd);
    CHECK(streq(snd, "win98rw test sound device"));
    /* the drivers survived the round trip */
    CHECK(cpl_devices(dv, 8, 0) == 2);
}

/* the language page: interface language, layout switching, Preload list */
static void test_lang(const char *dir)
{
    char win[300];
    snprintf(win, sizeof win, "%s/win/", dir);
    CHECK(cpl_load(win) == 1);
    struct cpl_lang l;
    cpl_get_lang(&l);           /* nothing in the registry: an American system */
    CHECK(l.langid == 0x409 && l.hotkey == CPL_ALTSHIFT && !l.russian && l.acp == 1252 && l.oemcp == 437);

    l.langid = 0x419;
    l.hotkey = CPL_CTRLSHIFT;
    l.russian = 1;
    CHECK(cpl_set_lang(&l) == 1);       /* the code page had to change */
    CHECK(cpl_save(win) == 0);
    CHECK(cpl_load(win) == 1);
    memset(&l, 0, sizeof l);
    cpl_get_lang(&l);
    CHECK(l.langid == 0x419 && l.hotkey == CPL_CTRLSHIFT && l.russian && l.acp == 1251 && l.oemcp == 866);
    CHECK(streq(reg_str(reg_open_path("HKEY_USERS\\.DEFAULT\\Control Panel\\International", 0), "Locale"), "00000419"));
    struct rkey *pre = reg_open_path("HKEY_USERS\\.DEFAULT\\Keyboard Layout\\Preload", 0);
    CHECK(streq(reg_str(pre, "1"), "00000409") && streq(reg_str(pre, "2"), "00000419") && !reg_value(pre, "3"));
    CHECK(streq(reg_str(reg_open_path("HKCU\\Keyboard Layout\\Toggle", 0), "Hotkey"), "2"));
    CHECK(streq(reg_str(reg_open_path("HKLM\\System\\CurrentControlSet\\Control\\Nls\\CodePage", 0), "ACP"), "1251"));
    CHECK(cpl_set_lang(&l) == 0);       /* again: 1251 already, nothing doubled */
    CHECK(streq(reg_str(pre, "2"), "00000419") && !reg_value(pre, "3"));

    /* English, no switching key, no Russian layout: the code page stays */
    l.langid = 0x409;
    l.hotkey = CPL_NOKEY;
    l.russian = 0;
    CHECK(cpl_set_lang(&l) == 0);
    CHECK(cpl_save(win) == 0);
    CHECK(cpl_load(win) == 1);
    cpl_get_lang(&l);
    CHECK(l.langid == 0x409 && l.hotkey == CPL_NOKEY && !l.russian && l.acp == 1251);
    pre = reg_open_path("HKCU\\Keyboard Layout\\Preload", 0);
    CHECK(streq(reg_str(pre, "1"), "00000409") && !reg_value(pre, "2"));
    CHECK(streq(reg_str(reg_open_path("HKCU\\Control Panel\\International", 0), "Locale"), "00000409"));

    /* other layouts keep their order, gaps close; Russian goes last */
    reg_set_str(pre, "1", "00000419");
    reg_set_str(pre, "3", "00000407");
    reg_set_str(reg_open_path("HKCU\\Keyboard Layout\\Toggle", 0), "Hotkey", "9");
    cpl_get_lang(&l);
    CHECK(l.russian && l.hotkey == CPL_ALTSHIFT);
    l.russian = 0;
    cpl_set_lang(&l);
    CHECK(streq(reg_str(pre, "1"), "00000407") && !reg_value(pre, "2") && !reg_value(pre, "3"));
    l.russian = 1;
    cpl_set_lang(&l);
    CHECK(streq(reg_str(pre, "1"), "00000407") && streq(reg_str(pre, "2"), "00000419") && !reg_value(pre, "3"));
    /* only Russian taken away: English is put in */
    reg_delete_value(pre, "1");
    reg_set_str(pre, "1", "00000419");
    reg_delete_value(pre, "2");
    l.russian = 0;
    cpl_set_lang(&l);
    CHECK(streq(reg_str(pre, "1"), "00000409") && !reg_value(pre, "2"));
    /* a Russian locale written another way */
    reg_set_str(reg_open_path("HKCU\\Control Panel\\International", 0), "Locale", "419");
    cpl_get_lang(&l);
    CHECK(l.langid == 0x419);
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        printf("usage: cfgtest scratch-dir TESTDRV.INF TESTVXD.VXD\n");
        return 2;
    }
    test_reg();
    test_ini();
    test_install(argv[1], argv[2], argv[3]);
    test_settings(argv[1]);
    test_lang(argv[1]);
    printf("CFGTEST: %s\n", fails ? "FAIL" : "PASS");
    return fails != 0;
}
