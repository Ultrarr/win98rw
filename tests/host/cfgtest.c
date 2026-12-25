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
#include "../../tools/drvinst/match.h"
#include "../../common/stdvga.h"
#include "../../common/monitor.h"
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

/* WritePrivateProfileString: what Windows 98 SE wrote (docs/cleanroom/wininit.md) */
static void test_ini_set(void)
{
    static const struct { const char *text, *key, *val, *want; } c[] = {
        { "", "NUL", "1", "[rename]\r\nNUL=1\r\n" },
        { "[Rename]\r\nNUL=1\r\nNUL=2\r\nb=3", "NUL", "4", "[Rename]\r\nNUL=4\r\nNUL=2\r\nb=3" },
        { "[Rename]\r\nNUL=1\r\nNUL=2\r\nb=3", "NUL", 0, "[Rename]\r\nNUL=2\r\nb=3" },
        { "[Rename]\r\nNUL=1\r\nb=3", "B", 0, "[Rename]\r\nNUL=1" },
        { "[rename]\r\nb=3", "c", "4", "[rename]\r\nb=3\r\nc=4" },
        { "[rename]\r\n C:\\D  =  1  \r\n", "c:\\d", "2", "[rename]\r\nC:\\D=2\r\n" },
        { "[rename]\r\na=1\r\n[x]\r\n[rename]\r\nNUL=2\r\n", "NUL", "3",
          "[rename]\r\na=1\r\nNUL=3\r\n[x]\r\n[rename]\r\nNUL=2\r\n" },
        { "[rename]\r\na=1\r\n[x]\r\n[rename]\r\nNUL=2\r\n", "NUL", 0,
          "[rename]\r\na=1\r\n[x]\r\n[rename]\r\nNUL=2\r\n" },
        { "[rename]\r\n\r\na=1\r\n\r\n; c\r\n\r\n[x]\r\n", "NUL", "3",
          "[rename]\r\n\r\na=1\r\n\r\n; c\r\nNUL=3\r\n\r\n[x]\r\n" },
        { "[rename]\r\n;NUL=1\r\nNUL\r\n", "NUL", "3", "[rename]\r\n;NUL=1\r\nNUL\r\nNUL=3\r\n" },
        { "[x]\r\na=b", "NUL", "1", "[x]\r\na=b\r\n\r\n[rename]\r\nNUL=1" },
        { "[x]\r\na=b\r\n\r\n", "NUL", "1", "[x]\r\na=b\r\n\r\n[rename]\r\nNUL=1\r\n\r\n" },
    };
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
        uint32_t n = 0;
        char *t = ini_set(c[i].text, (uint32_t)strlen(c[i].text), "rename", c[i].key, c[i].val, &n);
        CHECK(t && n == strlen(c[i].want) && !strcmp(t, c[i].want));
        free(t);
    }
}

/* The installer expands directory id 11 with the host's separator.
 * Separators in literal INF text stay as written. */
static void system_dir(const struct drv_ctx *c, char *out, size_t cap)
{
    snprintf(out, cap, "%sSYSTEM", c->windir);
    for (; *out; out++)
        if (*out == '/')
            *out = DRV_SEP;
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

    /* Update Driver must not replace a working binding if the file is
     * missing. The checks below reload the hives and verify the old one. */
    const char *broken = "[Version]\r\nClass=MEDIA\r\n[Manufacturer]\r\nTest=M\r\n"
                         "[M]\r\nBroken=Replace,*PNPB003\r\n[Replace]\r\n"
                         "CopyFiles=@missing.vxd\r\nAddReg=R\r\n[R]\r\nHKR,,Driver,,missing.vxd\r\n";
    snprintf(p, sizeof p, "%sBROKEN.INF", src);
    CHECK(drv_write_file(p, broken, (unsigned long)strlen(broken)) == 0);
    c.instance = "ROOT\\*PNPB003\\0000";
    c.require_files = 1;
    inf = drv_open(&c, p);
    CHECK(inf);
    if (inf) {
        m = drv_models(inf, &n);
        CHECK(n == 1 && drv_install(&c, m, "*PNPB003", key, sizeof key) && c.missing == 1);
        free(m);
        inf_free(inf);
    }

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
    CHECK(streq(reg_str(e, "Resources"), "IO 220-22F IRQ 5 DMA 1"));       /* TestSB.LC0 */
    CHECK(!reg_value(reg_open_path("HKLM\\Enum\\ROOT\\W98RW0001\\0000", 0), "Resources")); /* no LogConfig */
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
    char want[400], sys[320];
    system_dir(&c, sys, sizeof sys);
    snprintf(want, sizeof want, "%s\\testvxd.vxd", sys);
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
static char *slurp(const char *path)
{
    unsigned long n;
    return drv_read_file(path, &n);
}

/* Include/Needs/AlsoInstall, .HW, UpdateIniFields, UpdateAutoBat,
 * UpdateCfgSys and DRVINST /R (tests/drivers/inc, tools/drvinst/inf) */
static void test_includes(const char *dir, const char *testdrv)
{
    char drivers[300], root[300], img[300], win[300], p[1200];
    snprintf(drivers, sizeof drivers, "%s", testdrv);
    char *sl = strrchr(drivers, '/');
    if (sl)
        sl[1] = 0;
    else
        snprintf(drivers, sizeof drivers, "./");
    snprintf(root, sizeof root, "%s../../", drivers);
    snprintf(img, sizeof img, "%s/inc/", dir);
    snprintf(win, sizeof win, "%sWINDOWS/", img);
    snprintf(p, sizeof p, "rm -rf '%s' && mkdir -p '%sINF' '%ssrc' && cp '%s'tools/drvinst/inf/*.INF '%sINF/' && cp '%s'inc/* '%ssrc/'",
             img, win, img, root, win, drivers, img);
    CHECK(system(p) == 0);
    snprintf(p, sizeof p, "%sSYSTEM.INI", win);
    const char *ini = "[boot]\r\nshell=COMMAND.COM\r\ndrivers=mmsystem.dll msmixmgr.dll ; comment\r\n\r\n"
                      "[386Enh]\r\nEMMExclude=A000-AFFF\r\nWild=old1.dll other.dll\r\n";
    drv_write_file(p, ini, (unsigned long)strlen(ini));
    snprintf(p, sizeof p, "%sAUTOEXEC.BAT", img);
    const char *bat = "@ECHO OFF\r\nSET BLASTER=A220 I5\r\nC:\\OLDINIT.EXE /x\r\nPATH C:\\WINDOWS;C:\\\r\n"
                      "C:\\WINDOWS\\W98RW\r\n:END\r\n";
    drv_write_file(p, bat, (unsigned long)strlen(bat));
    snprintf(p, sizeof p, "%sFDCONFIG.SYS", img);
    const char *cfg = "FILES=40\r\nBUFFERS=20\r\nLASTDRIVE=Z\r\nDEVICE=C:\\OLDDRV.SYS\r\n";
    drv_write_file(p, cfg, (unsigned long)strlen(cfg));

    struct drv_ctx c;
    memset(&c, 0, sizeof c);
    c.windir = win;
    c.quiet = 1;
    snprintf(p, sizeof p, "%ssrc/INCTEST.INF", img);
    struct inf *inf = drv_open(&c, p);
    CHECK(inf);
    if (!inf)
        return;
    int n;
    struct drv_model *m = drv_models(inf, &n);
    CHECK(n == 2);
    char key[120];
    const struct drv_model *wdm = drv_find(m, n, "PCI\\VEN_1234&DEV_5678");
    CHECK(wdm && !drv_install(&c, wdm, 0, key, sizeof key));
    CHECK(drv_reg_load(win) == 1);
    char kp[200];
    snprintf(kp, sizeof kp, "HKLM\\System\\CurrentControlSet\\Services\\Class\\%s", key);
    struct rkey *hkr = reg_open_path(kp, 0);
    CHECK(streq(reg_str(hkr, "DevLoader"), "*ntkern"));     /* KS.INF's KS.Registration */
    CHECK(streq(reg_str(hkr, "VendorNeeds"), "1"));         /* Needs=DefaultInstall */
    CHECK(streq(reg_str(hkr, "VendorAlso"), "1"));          /* AlsoInstall */
    CHECK(streq(reg_str(reg_open_path("HKLM\\Software\\win98rw\\IncTest", 0), "Own"), "own"));
    CHECK(streq(reg_str(reg_open_path("HKLM\\Enum\\PCI\\VEN_1234&DEV_5678\\0000", 0), "HwValue"), "hw"));
    CHECK(c.ninc == 0);

    const struct drv_model *dos = drv_find(m, n, "*W98RW02");
    c.copied = c.missing = 0;
    CHECK(dos && !drv_install(&c, dos, 0, key, sizeof key));
    CHECK(c.copied == 1 && c.restart);
    snprintf(p, sizeof p, "%sSYSTEM.INI", win);
    char *t = slurp(p);
    CHECK(t && strstr(t, "drivers=mmsystem.dll new.drv\r\n"));
    CHECK(t && strstr(t, "EMMExclude=A000-AFFF,C000-CFFF\r\n"));
    CHECK(t && strstr(t, "Wild=new.dll other.dll\r\n"));
    CHECK(t && strstr(t, "IncTest=1\r\n"));
    free(t);
    snprintf(p, sizeof p, "%sAUTOEXEC.BAT", img);
    t = slurp(p);
    char want[600], sys[320];
    system_dir(&c, sys, sizeof sys);
    snprintf(want, sizeof want, "@ECHO OFF\r\nPATH %s;C:\\WINDOWS;C:\\\r\ndosinit.exe /q\r\nC:\\WINDOWS\\W98RW\r\n:END\r\n", sys);
    CHECK(t && streq(t, want));
    if (t && !streq(t, want))
        printf("AUTOEXEC.BAT:\n%s", t);
    free(t);
    snprintf(p, sizeof p, "%sFDCONFIG.SYS", img);
    t = slurp(p);
    CHECK(t && streq(t, "DEVICE=C:\\WINDOWS\\dosdrv.sys /x\r\nFILES=60\r\nBUFFERS=20\r\nLASTDRIVE=Z\r\n"));
    if (t && !strstr(t, "FILES=60"))
        printf("FDCONFIG.SYS:\n%s", t);
    free(t);

    /* removal: the uninstall directives, the driver key and Enum key */
    snprintf(p, sizeof p, "%sSYSTEM/dosdrv.sys", win);
    t = slurp(p);
    CHECK(t != 0);
    free(t);
    CHECK(!drv_remove(&c, "*W98RW02"));
    t = slurp(p);
    CHECK(!t);
    free(t);
    CHECK(drv_reg_load(win) == 1);
    CHECK(!reg_open_path("HKLM\\Enum\\ROOT\\*W98RW02\\0000", 0));
    snprintf(kp, sizeof kp, "HKLM\\System\\CurrentControlSet\\Services\\Class\\%s", key);
    CHECK(!reg_open_path(kp, 0));
    CHECK(!reg_open_path("HKLM\\Software\\win98rw\\IncDos", 0));
    CHECK(reg_open_path("HKLM\\Enum\\PCI\\VEN_1234&DEV_5678\\0000", 0) != 0);
    snprintf(p, sizeof p, "%sSYSTEM.INI", win);
    t = slurp(p);
    CHECK(t && !strstr(t, "IncTest=1"));
    free(t);
    CHECK(drv_remove(&c, "*W98RW02") != 0);         /* nothing left to remove */
    free(m);
    inf_free(inf);
}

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
    /* the wallpaper and the background colour */
    struct cpl_desktop dk;
    cpl_get_desktop(&dk);
    CHECK(!dk.wallpaper[0] && dk.style == CPL_WP_CENTER && dk.color == 0x808000);
    snprintf(dk.wallpaper, sizeof dk.wallpaper, "C:\\WINDOWS\\CLOUDS.BMP");
    dk.style = CPL_WP_STRETCH;
    dk.color = 0x123456;
    cpl_set_desktop(&dk);
    CHECK(streq(reg_str(reg_open_path("HKEY_USERS\\.DEFAULT\\Control Panel\\Colors", 0), "Background"), "86 52 18"));
    CHECK(streq(reg_str(reg_open_path("HKEY_USERS\\.DEFAULT\\Control Panel\\Desktop", 0), "WallpaperStyle"), "2"));
    memset(&dk, 0, sizeof dk);
    cpl_get_desktop(&dk);
    CHECK(streq(dk.wallpaper, "C:\\WINDOWS\\CLOUDS.BMP") && dk.style == CPL_WP_STRETCH && dk.color == 0x123456);
    dk.style = CPL_WP_TILE;
    dk.wallpaper[0] = 0;
    cpl_set_desktop(&dk);
    cpl_get_desktop(&dk);
    CHECK(!dk.wallpaper[0] && dk.style == CPL_WP_TILE);
    CHECK(streq(reg_str(reg_open_path("HKEY_USERS\\.DEFAULT\\Control Panel\\Desktop", 0), "Wallpaper"), "(None)"));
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

/* A device disabled globally need not have a hardware profile key. */
static void test_device_flags(void)
{
    const char *id = "ROOT\\W98RWDEL\\0000";
    const char *profile = "HKLM\\Config\\0001\\Enum\\ROOT\\W98RWDEL\\0000";
    reg_clear();
    struct rkey *device = reg_open_path("HKLM\\Enum\\ROOT\\W98RWDEL\\0000", 1);
    CHECK(reg_set_dword(device, "ConfigFlags", 0x201) == 0);
    CHECK(cpl_dev_disabled(id));
    CHECK(cpl_set_dev_disabled(id, 0));
    CHECK(!cpl_dev_disabled(id));
    CHECK(!reg_open_path(profile, 0));
    struct rval *v = reg_value(device, "ConfigFlags");
    CHECK(v && v->type == REG_DWORD && v->len == 4 && !memcmp(v->data, "\0\2\0\0", 4));

    /* Both keys can carry other flags alongside bit 0. */
    struct rkey *k = reg_open_path(profile, 1);
    CHECK(reg_set(k, "CSConfigFlags", REG_BINARY, "\4", 1) == 0);
    CHECK(cpl_set_dev_disabled(id, 1));
    CHECK(cpl_dev_disabled(id));
    CHECK(reg_set_dword(device, "ConfigFlags", 0x201) == 0);
    CHECK(cpl_set_dev_disabled(id, 0));
    CHECK(!cpl_dev_disabled(id));
    v = reg_value(k, "CSConfigFlags");
    CHECK(v && v->len && v->data[0] == 4);
    struct rkey *db = reg_open_path("HKLM\\System\\CurrentControlSet\\Control\\IDConfigDB", 1);
    CHECK(!reg_set_dword(db, "CurrentConfig", 2));
    CHECK(cpl_set_dev_disabled(id, 1) && cpl_dev_disabled(id));
    CHECK(reg_open_path("HKLM\\Config\\0002\\Enum\\ROOT\\W98RWDEL\\0000", 0));
    CHECK(!reg_set_dword(db, "CurrentConfig", 1));
    CHECK(!cpl_dev_disabled(id) && v->data[0] == 4);
    CHECK(!reg_set_dword(db, "CurrentConfig", 10000));
    CHECK(reg_predef(HKEY_CURRENT_CONFIG) == reg_open_path("HKLM\\Config\\0001", 0));
    reg_clear();
}

/* the win98rw switches: the table and their values in the registry */
static void test_options(const char *dir)
{
    char win[300], v[64];
    snprintf(win, sizeof win, "%s/win/", dir);
    for (int i = 0; i < cpl_nopts; i++) {
        const struct cpl_opt *o = &cpl_opts[i];
        CHECK(cpl_opt_find(o->name) == o);          /* the names are unique */
        CHECK(o->group < OPT_NGROUPS && o->str >= 1000);
        if (o->kind == OPT_CHOICE) {
            CHECK(o->values && cpl_opt_choice(o, NULL) == o->def);
            cpl_opt_value(o, o->def, v, sizeof v);
            CHECK(v[0] && cpl_opt_choice(o, v) == o->def);
        }
        if (o->kind == OPT_NUMBER)
            CHECK(o->lo <= o->def && o->def <= o->hi);
        for (int k = 0; k < i; k++)
            CHECK(cpl_opts[k].str != o->str);
    }
    const struct cpl_opt *dr = cpl_opt_find("dosrun");
    CHECK(dr && cpl_opt_choice(dr, "disk") == 2 && cpl_opt_choice(dr, "nonsense") == -1);
    cpl_opt_value(dr, 3, v, sizeof v);
    CHECK(streq(v, "OFF"));
    cpl_opt_value(dr, 9, v, sizeof v);
    CHECK(v[0] == 0);

    CHECK(cpl_load(win) == 1);
    CHECK(!cpl_get_opt("DOSRUN", v, sizeof v) && v[0] == 0);
    cpl_set_opt("DOSRUN", "DISK");
    cpl_set_opt("VCACHE", "512");
    reg_set_dword(reg_open_path(CPL_OPT_KEY, 1), "PCSPK", 80);    /* a DWORD reads as decimal */
    CHECK(cpl_save(win) == 0);
    CHECK(cpl_load(win) == 1);
    CHECK(cpl_get_opt("DOSRUN", v, sizeof v) && streq(v, "DISK"));
    CHECK(cpl_get_opt("vcache", v, sizeof v) && streq(v, "512"));
    CHECK(cpl_get_opt("PCSPK", v, sizeof v) && streq(v, "80"));
    cpl_set_opt("DOSRUN", NULL);
    cpl_set_opt("VCACHE", "");
    cpl_set_opt("PCSPK", NULL);
    cpl_set_opt("USB", NULL);                                   /* never set: nothing happens */
    CHECK(cpl_save(win) == 0);
    CHECK(cpl_load(win) == 1);
    CHECK(!cpl_get_opt("DOSRUN", v, sizeof v) && !cpl_get_opt("VCACHE", v, sizeof v) && !cpl_get_opt("PCSPK", v, sizeof v));
}


/* The standard display adapter the kernel writes for a PCI display card
 * without a driver (common/stdvga.c): the ids and keys as Windows 98 SE
 * wrote them for QEMU's VMware SVGA (docs/cleanroom/configmg.md), and a
 * driver installed later takes the key over. */
static void test_stdvga(const char *dir)
{
    static const char node[] = "PCI\\VEN_15AD&DEV_0405&SUBSYS_040515AD&REV_00\\BUS_00&DEV_02&FUNC_00";
    char win[300], p[400], ep[200];
    snprintf(win, sizeof win, "%s/vga/", dir);
    snprintf(p, sizeof p, "rm -rf '%s' && mkdir -p '%s'", win, win);
    CHECK(system(p) == 0);
    snprintf(p, sizeof p, "%sSYSTEM.REG", win);
    drv_write_file(p, "REGEDIT4\r\n", 10);
    CHECK(drv_reg_load(win) == 1);
    snprintf(ep, sizeof ep, "HKLM\\Enum\\%s", node);
    struct rkey *ek = reg_open_path(ep, 1);
    stdvga_ids(ek, 0x040515ADu, 0x040515ADu, 0, 0x030000);
    CHECK(streq(reg_str(ek, "HardwareID"),
                "PCI\\VEN_15AD&DEV_0405&SUBSYS_040515AD&REV_00,PCI\\VEN_15AD&DEV_0405&SUBSYS_040515AD,"
                "PCI\\VEN_15AD&DEV_0405&REV_00&CC_0300,PCI\\VEN_15AD&DEV_0405&CC_030000,PCI\\VEN_15AD&DEV_0405&CC_0300"));
    CHECK(streq(reg_str(ek, "CompatibleIDs"),
                "PCI\\VEN_15AD&DEV_0405&REV_00,PCI\\VEN_15AD&DEV_0405,PCI\\VEN_15AD&CC_030000,PCI\\VEN_15AD&CC_0300,"
                "PCI\\VEN_15AD,PCI\\CC_030000,PCI\\CC_0300"));
    CHECK(streq(reg_str(ek, "HWRevision"), "000"));
    /* present ids are left alone */
    reg_set_str(ek, "HWRevision", "001");
    stdvga_ids(ek, 0x040515ADu, 0x040515ADu, 0, 0x030000);
    CHECK(streq(reg_str(ek, "HWRevision"), "001"));

    CHECK(!stdvga_is(0) && !stdvga_is("Display\\0000"));
    CHECK(streq(stdvga_install(ek), "Display\\0000"));
    CHECK(streq(reg_str(ek, "Class"), "Display") && streq(reg_str(ek, "Mfg"), "(Standard display types)"));
    CHECK(streq(reg_str(ek, "DeviceDesc"), STDVGA_DESC));
    struct rkey *dk = reg_open_path("HKLM\\System\\CurrentControlSet\\Services\\Class\\Display\\0000", 0);
    CHECK(streq(reg_str(dk, "DriverDesc"), STDVGA_DESC) && streq(reg_str(dk, "MatchingDeviceId"), "PCI\\CC_0300"));
    CHECK(streq(reg_str(dk, "DevLoader"), "*vdd") && streq(reg_str(dk, "Ver"), "4.0"));
    CHECK(streq(reg_str(reg_open_path("HKLM\\System\\CurrentControlSet\\Services\\Class\\Display", 0), ""),
                "Display adapters"));
    CHECK(stdvga_is("Display\\0000") && stdvga_is("display\\0000"));
    /* a second card gets the next key; a key in use is not dropped */
    struct rkey *ek2 = reg_open_path("HKLM\\Enum\\PCI\\VEN_102C&DEV_00C0&SUBSYS_00000000&REV_00\\BUS_00&DEV_03&FUNC_00", 1);
    CHECK(streq(stdvga_install(ek2), "Display\\0001"));
    stdvga_drop("Display\\0001");
    CHECK(reg_open_path("HKLM\\System\\CurrentControlSet\\Services\\Class\\Display\\0001", 0) != 0);
    reg_delete_key(ek2);
    stdvga_drop("Display\\0001");
    CHECK(!reg_open_path("HKLM\\System\\CurrentControlSet\\Services\\Class\\Display\\0001", 0));

    /* DRVINST /F sees no driver yet */
    struct hw_dev d;
    memset(&d, 0, sizeof d);
    snprintf(d.instance, sizeof d.instance, "%s", node);
    hw_read_drivers(&d, 1);
    CHECK(d.driver[0] == 0);
    CHECK(drv_reg_save(win) == 0);

    /* a driver for the card takes the key over and leaves nothing of the
     * standard adapter behind */
    snprintf(p, sizeof p, "%sVGATEST.INF", win);
    const char *inf_text = "[Version]\r\nSignature=\"$CHICAGO$\"\r\nClass=Display\r\nProvider=win98rw\r\n"
                           "[Manufacturer]\r\nwin98rw=M\r\n[M]\r\n\"win98rw test SVGA\"=T,PCI\\VEN_15AD&DEV_0405\r\n"
                           "[T]\r\nAddReg=T.AddReg\r\n[T.AddReg]\r\nHKR,DEFAULT,drv,,test.drv\r\n";
    drv_write_file(p, inf_text, (unsigned long)strlen(inf_text));
    struct drv_ctx c;
    memset(&c, 0, sizeof c);
    c.windir = win;
    c.quiet = 1;
    c.instance = node;
    struct inf *inf = drv_open(&c, p);
    CHECK(inf);
    if (!inf)
        return;
    int n;
    struct drv_model *m = drv_models(inf, &n);
    char key[100] = "";
    CHECK(n == 1 && drv_install(&c, m, "PCI\\VEN_15AD&DEV_0405", key, sizeof key) == 0);
    CHECK(streq(key, "Display\\0000"));
    CHECK(drv_reg_load(win) == 1);
    dk = reg_open_path("HKLM\\System\\CurrentControlSet\\Services\\Class\\Display\\0000", 0);
    CHECK(streq(reg_str(dk, "DriverDesc"), "win98rw test SVGA") && !reg_str(dk, "Ver"));
    CHECK(streq(reg_str(reg_open(dk, "DEFAULT", 0), "drv"), "test.drv") && reg_str(dk, "InfPath"));
    CHECK(!stdvga_is("Display\\0000"));
    hw_read_drivers(&d, 1);
    CHECK(streq(d.driver, "Display\\0000"));
    free(m);
    inf_free(inf);
}

/* A monitor's EDID: letters' id, product, features, established timings,
 * then a range and a name descriptor when given */
static void edid_make(uint8_t *e, unsigned product, uint8_t features, uint8_t est1, uint8_t est2, const uint8_t *range,
                      const char *name)
{
    memset(e, 0, EDID_SIZE);
    memset(e + 1, 0xFF, 6);
    e[8] = 0x51;                        /* TST */
    e[9] = 0x74;
    e[10] = (uint8_t)product;
    e[11] = (uint8_t)(product >> 8);
    e[18] = 1;
    e[19] = 3;
    e[24] = features;
    e[35] = est1;
    e[36] = est2;
    memset(e + 38, 1, 16);
    if (range) {
        e[57] = 0xFD;
        memcpy(e + 59, range, 4);
    }
    if (name) {
        e[75] = 0xFC;
        memset(e + 77, ' ', 13);
        memcpy(e + 77, name, strlen(name));
        e[77 + strlen(name)] = '\n';
    }
}

static int mon_is(const struct monitor_info *m, unsigned flags, unsigned min, unsigned max, unsigned hlo, unsigned hhi,
                  unsigned vlo, unsigned vhi, int hpol, int vpol)
{
    int ok = m->flags == flags && m->refresh_min == min && m->refresh_max == max && m->low_horz == hlo &&
             m->high_horz == hhi && m->low_vert == vlo && m->high_vert == vhi && m->hsync_pol == hpol && m->vsync_pol == vpol;
    if (!ok)
        printf("monitor: flags %x, %u-%u Hz, h %u-%u, v %u-%u, %x %x\n", m->flags, m->refresh_min, m->refresh_max, m->low_horz,
               m->high_horz, m->low_vert, m->high_vert, m->hsync_pol, m->vsync_pol);
    return ok;
}

/* The monitor's keys and its numbers in DISPLAYINFO (common/monitor.c),
 * as measured on Windows 98 SE (docs/cleanroom/configmg.md, "The
 * monitor's devnode"; vdd.md, "Monitor data"). */
static void test_monitor(const char *dir)
{
#define MCLASS "HKLM\\System\\CurrentControlSet\\Services\\Class\\Monitor"
    static const char card[] = "PCI\\VEN_1002&DEV_4750&SUBSYS_00000000&REV_5C\\BUS_00&DEV_11&FUNC_00";
    static const uint8_t range[4] = { 45, 125, 30, 115 };   /* Hz, kHz */
    uint8_t e[EDID_SIZE];
    char win[300], p[400], id[200], ep[240];
    struct monitor_info m;
    snprintf(win, sizeof win, "%s/monitor/", dir);
    snprintf(p, sizeof p, "rm -rf '%s' && mkdir -p '%s'", win, win);
    CHECK(system(p) == 0);
    snprintf(p, sizeof p, "%sSYSTEM.REG", win);
    drv_write_file(p, "REGEDIT4\r\n", 10);
    CHECK(drv_reg_load(win) == 1);

    /* no answer: the default monitor, without data */
    CHECK(monitor_node(id, sizeof id, card, 0) && streq(id, "MONITOR\\DEFAULT_MONITOR\\0001"));
    struct rkey *ek = reg_open_path("HKLM\\Enum\\MONITOR\\DEFAULT_MONITOR\\0001", 0);
    struct rkey *dk = reg_open_path(MCLASS "\\0000", 0);
    CHECK(streq(reg_str(ek, "Driver"), "Monitor\\0000") && streq(reg_str(ek, "DeviceDesc"), "Default Monitor"));
    CHECK(streq(reg_str(dk, "MatchingDeviceId"), "Monitor\\Default_Monitor") && reg_open(dk, "MODES\\640,480", 0));
    monitor_info(&m, ek, dk, "-1", 640, 480);
    CHECK(mon_is(&m, 0x80, 0, 0, 0, 0, 0, 0, 0, 0));
    monitor_info(&m, ek, dk, 0, 640, 480);
    CHECK(mon_is(&m, 0x380, 0, 0, 0, 0, 0, 0, 0, 0));

    /* a monitor with DDC */
    edid_make(e, 0x3D5E, 0xE8, 0x21, 0x0C, range, "Test 17\"");
    CHECK(monitor_edid_ok(e));
    CHECK(monitor_node(id, sizeof id, card, e));
    CHECK(streq(id, "MONITOR\\TKT3D5E\\PCI_VEN_1002&DEV_4750&SUBSYS_00000000&REV_5C_BUS_00&DEV_11&FUNC_00"));
    snprintf(ep, sizeof ep, "HKLM\\Enum\\%s", id);
    ek = reg_open_path(ep, 0);
    dk = reg_open_path(MCLASS "\\0001", 0);
    CHECK(streq(reg_str(ek, "Driver"), "Monitor\\0001") && streq(reg_str(ek, "FriendlyName"), "Test 17\""));
    CHECK(streq(reg_str(ek, "MonitorRanges"), "30-115,45-125,+,+") && streq(reg_str(ek, "MaxResolution"), "1024,768"));
    CHECK(streq(reg_str(ek, "DPMS"), "1") && streq(reg_str(ek, "HardwareID"), "*PNP09FF"));
    CHECK(reg_value(ek, "EDID") && reg_value(ek, "EDID")->len == EDID_SIZE);
    CHECK(streq(reg_str(dk, "DriverDesc"), "Plug and Play Monitor") && monitor_is_generic("Monitor\\0001"));
    /* known now: another answer, or none, changes nothing */
    e[60] = 200;
    CHECK(monitor_node(id, sizeof id, card, e) && streq(reg_str(ek, "MonitorRanges"), "30-115,45-125,+,+"));
    CHECK(monitor_node(id, sizeof id, card, 0) && strstr(id, "TKT3D5E"));

    /* RefreshRate; the timings of the EDID at the mode widen the ranges */
    monitor_info(&m, ek, dk, "-1", 640, 480);
    CHECK(mon_is(&m, 0, 59, 125, 30, 115, 45, 125, '+', '+'));
    monitor_info(&m, ek, dk, "-1", 1024, 768);
    CHECK(mon_is(&m, 0, 45, 125, 30, 115, 45, 125, '+', '+'));
    monitor_info(&m, ek, dk, "75", 640, 480);
    CHECK(mon_is(&m, 0x280, 0, 75, 0, 0, 0, 0, 0, 0));
    static const char *const off[] = { 0, "0", "-2", "60,72", "75.5", " 75", "" };
    for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++) {
        monitor_info(&m, ek, dk, off[i], 640, 480);
        CHECK(mon_is(&m, 0x180, 0, 0, 0, 0, 0, 0, 0, 0));
    }
    static const struct { const char *s; unsigned w, h, min, max, hlo, hhi, vlo, vhi; int hp, vp; } r[] = {
        { "30.9-61.9,45-200.5,-,+", 640, 480, 59, 121, 30, 61, 45, 200, '-', '+' },
        { "30-115,45-125,+,+", 800, 600, 47, 125, 30, 115, 45, 125, '+', '+' },
        { "30-115,45-125,+,+", 1600, 1200, 45, 88, 30, 115, 45, 125, '+', '+' },
        { "30-90,40-200,+,+", 1152, 864, 40, 96, 30, 90, 40, 200, '+', '+' },
        { "31,60,-,-", 640, 480, 0, 60, 0, 31, 0, 60, '-', '-' },
        { "30-35,50-90,+,+", 1024, 768, 50, 70, 30, 35, 50, 90, '+', '+' },     /* 42, then the EDID's 60 and 70 */
        { "30-35,50-90,+,+", 1152, 864, 37, 37, 30, 35, 50, 90, '+', '+' },     /* below the monitor's rates */
        { "100-115,85-90,+,+", 1152, 864, 90, 90, 100, 115, 85, 90, '+', '+' }, /* above them */
    };
    for (unsigned i = 0; i < sizeof r / sizeof r[0]; i++) {
        reg_set_str(ek, "MonitorRanges", r[i].s);
        monitor_info(&m, ek, dk, "-1", r[i].w, r[i].h);
        CHECK(mon_is(&m, 0, r[i].min, r[i].max, r[i].hlo, r[i].hhi, r[i].vlo, r[i].vhi, r[i].hp, r[i].vp));
    }
    /* no ranges, or nonsense: the EDID's highest rate at the mode */
    static const char *const bad[] = { "", "x", "30-60", "30-60,", "a-b,1-2", "30-,50-60" };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        reg_set_str(ek, "MonitorRanges", bad[i]);
        monitor_info(&m, ek, dk, "-1", 1024, 768);
        CHECK(mon_is(&m, 0x280, 0, 70, 0, 0, 0, 0, 0, 0));
        monitor_info(&m, ek, dk, "-1", 1152, 864);
        CHECK(mon_is(&m, 0x280, 0, 0, 0, 0, 0, 0, 0, 0));
    }
    /* standard and detailed timings: five bits of refresh rate, whole Hz */
    e[38] = 800 / 8 - 31;
    e[39] = 0x40 | (90 - 60);
    e[40] = 800 / 8 - 31;
    e[41] = 0x40 | (100 - 60);
    static const uint8_t det[8] = { 0xD5, 0x09, 0x80, 0xA0, 0x20, 0xE0, 0x2D, 0x10 };     /* 25.17 MHz, 640x480 */
    memcpy(e + 90, det, sizeof det);
    reg_set(ek, "EDID", REG_BINARY, e, EDID_SIZE);
    monitor_info(&m, ek, dk, "-1", 800, 600);
    CHECK(mon_is(&m, 0x280, 0, 90, 0, 0, 0, 0, 0, 0));
    e[35] = 0;
    reg_set(ek, "EDID", REG_BINARY, e, EDID_SIZE);
    monitor_info(&m, ek, dk, "-1", 640, 480);
    CHECK(mon_is(&m, 0x280, 0, 59, 0, 0, 0, 0, 0, 0));

    /* the driver's MODES come first: the nearest width, all its ModeN */
    reg_set_str(ek, "MonitorRanges", "30-115,45-125,+,+");
    struct rkey *mk = reg_open(dk, "MODES\\800,500", 1);
    reg_set_str(mk, "Mode1", "30-40,50-61,-,-");
    reg_set_str(mk, "Mode2", "31-65,55-101,-,+");
    reg_set_str(mk, "Mode4", "10-200,10-200,+,+");
    reg_set_str(reg_open(dk, "MODES\\800,600", 1), "Mode1", "30-35,50-90,+,+");
    monitor_info(&m, ek, dk, "-1", 640, 480);
    CHECK(mon_is(&m, 0, 59, 101, 31, 65, 55, 101, '-', '+'));
    /* a key without Mode1: the ranges, not another key */
    monitor_info(&m, ek, dk, "-1", 1600, 1200);
    CHECK(mon_is(&m, 0, 45, 88, 30, 115, 45, 125, '+', '+'));
    CHECK(drv_reg_save(win) == 0);

    /* DRVINST: the monitor is known by its key, and an INF's driver takes
     * the generic key over */
    struct hw_dev d;
    hw_node_ids(&d, id, "*PNP09FF", "", "Plug and Play Monitor");
    CHECK(d.nids == 2 && d.nhw == 1 && !cfg_stricmp(d.ids[0], "MONITOR\\TKT3D5E") && streq(d.ids[1], "*PNP09FF"));
    hw_read_drivers(&d, 1);
    CHECK(d.driver[0] == 0);
    snprintf(p, sizeof p, "%sMONTEST.INF", win);
    const char *inf_text = "[Version]\r\nSignature=\"$CHICAGO$\"\r\nClass=Monitor\r\nProvider=win98rw\r\n"
                           "[Manufacturer]\r\nwin98rw=M\r\n[M]\r\n\"win98rw test monitor\"=T,Monitor\\TKT3D5E\r\n"
                           "[T]\r\nAddReg=T.AddReg\r\n[T.AddReg]\r\nHKR,\"MODES\\1280,1024\",Mode1,,\"31.0-65.0,55.0-100.0,+,+\"\r\n";
    drv_write_file(p, inf_text, (unsigned long)strlen(inf_text));
    struct drv_ctx c;
    memset(&c, 0, sizeof c);
    c.windir = win;
    c.quiet = 1;
    c.instance = id;
    struct inf *inf = drv_open(&c, p);
    CHECK(inf);
    if (!inf)
        return;
    int n;
    struct drv_model *md = drv_models(inf, &n);
    char key[100] = "";
    CHECK(n == 1 && drv_install(&c, md, "Monitor\\TKT3D5E", key, sizeof key) == 0 && streq(key, "Monitor\\0001"));
    CHECK(drv_reg_load(win) == 1);
    ek = reg_open_path(ep, 0);
    dk = reg_open_path(MCLASS "\\0001", 0);
    CHECK(streq(reg_str(ek, "HardwareID"), "Monitor\\TKT3D5E") && !reg_str(ek, "FriendlyName") && reg_str(ek, "MonitorRanges"));
    CHECK(streq(reg_str(dk, "DriverDesc"), "win98rw test monitor") && !reg_open(dk, "MODES\\1600,1200", 0));
    CHECK(!monitor_is_generic("Monitor\\0001"));
    hw_read_drivers(&d, 1);
    CHECK(streq(d.driver, "Monitor\\0001"));
    monitor_info(&m, ek, dk, "-1", 1280, 1024);
    CHECK(mon_is(&m, 0, 55, 58, 31, 65, 55, 100, '+', '+'));
    free(md);
    inf_free(inf);
}

/* The devices another driver's or the kernel's enumerator made */
static void test_nodes(void)
{
    static struct hw_dev d;
    hw_node_ids(&d, "ISAPNP\\YMH0021_DEV0000\\80860001", "*YMH0021,ISAPNP\\YMH0021_DEV0000", "*PNPB003,*PNPB02F",
                "OPL3-SAX Sound Board");
    CHECK(streq(d.instance, "ISAPNP\\YMH0021_DEV0000\\80860001") && streq(d.what, "OPL3-SAX Sound Board"));
    CHECK(d.nhw == 2 && d.nids == 4 && streq(d.ids[0], "*YMH0021") && streq(d.ids[1], "ISAPNP\\YMH0021_DEV0000"));
    CHECK(streq(d.ids[2], "*PNPB003") && streq(d.ids[3], "*PNPB02F"));
    /* no HardwareID: the key without its instance */
    hw_node_ids(&d, "VIRTUAL\\JOYSTICK\\PCI&VEN_12EB&DEV_0002", NULL, "", NULL);
    CHECK(d.nhw == 1 && d.nids == 1 && streq(d.ids[0], "VIRTUAL\\JOYSTICK") && streq(d.what, "VIRTUAL\\JOYSTICK"));
    /* a key of two parts is all id */
    hw_node_ids(&d, "VIRTUAL\\JOYSTICK", "", NULL, "");
    CHECK(d.nids == 1 && streq(d.ids[0], "VIRTUAL\\JOYSTICK"));
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        printf("usage: cfgtest scratch-dir TESTDRV.INF TESTVXD.VXD\n");
        return 2;
    }
    test_reg();
    test_ini();
    test_ini_set();
    test_install(argv[1], argv[2], argv[3]);
    test_includes(argv[1], argv[2]);
    test_settings(argv[1]);
    test_lang(argv[1]);
    test_options(argv[1]);
    test_device_flags();
    test_stdvga(argv[1]);
    test_monitor(argv[1]);
    test_nodes();
    printf("CFGTEST: %s\n", fails ? "FAIL" : "PASS");
    return fails != 0;
}
