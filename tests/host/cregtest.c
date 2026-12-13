/* Host unit test for common/creg.c: REGEDIT4 text -> tree -> CREG image
 * -> tree gives the same text; damaged images are refused without
 * reading outside them (run under AddressSanitizer). With a file argument
 * (a real SYSTEM.DAT) it also reads, writes and rereads that.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/reg.h"
#include "../../common/creg.h"

static int live, refuse;
void *cfg_alloc(uint32_t n)
{
    void *p = refuse ? NULL : malloc(n ? n : 1);
    if (p)
        live++;
    return p;
}

void cfg_free(void *p)
{
    if (p)
        live--;
    free(p);
}

static char *text(void)
{
    uint32_t n = reg_save(NULL, 0);
    char *t = malloc(n + 1);
    reg_save(t, n + 1);
    return t;
}

static uint8_t *image(uint32_t hkey, uint32_t *n)
{
    *n = creg_save(reg_predef(hkey), NULL, 0);
    uint8_t *b = malloc(*n);
    if (creg_save(reg_predef(hkey), b, *n) != *n)
        exit(10);
    return b;
}

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("cregtest: FAIL: %s\n", what); fails++; } } while (0)

static void updates(void)
{
    struct rkey *root = reg_predef(HKEY_LOCAL_MACHINE);
    int before = live;
    struct rkey *k = reg_open(root, "Device", 1);
    CHECK(k && live == before + 1, "one allocation for a key and its name");
    CHECK(!reg_set_str(k, "Driver", "Display") && !reg_set(k, NULL, REG_BINARY, NULL, 0),
          "named and empty default value");
    CHECK(live == before + 3, "one allocation per value");
    struct rval *v = reg_value_at(k, 0);
    CHECK(v && !reg_set(k, v->name, v->type, v->data, v->len), "replace from own name and data");
    CHECK(!reg_set(k, "DRIVER", REG_SZ, "Audio", 5), "replace without trailing NUL");
    refuse = 1;
    CHECK(reg_set_dword(k, "driver", 1) == -1, "failed replacement");
    refuse = 0;
    v = reg_value_at(k, 0);
    CHECK(v && !strcmp(v->name, "Driver") && v->type == REG_SZ && v->len == 6 &&
          !memcmp(v->data, "Audio", 6) && v->data[6] == 0, "preserve spelling, contents and order");
    v = reg_value_at(k, 1);
    CHECK(v && !v->name[0] && !v->len && !v->data[0], "zero length binary");
    CHECK(!reg_delete_value(k, NULL) && !reg_delete_key(k) && live == before, "free whole subtree");
}

static void roundtrip(const char *what)
{
    char *before = text();
    uint32_t ns, nu;
    uint8_t *s = image(HKEY_LOCAL_MACHINE, &ns), *u = image(HKEY_USERS, &nu);
    reg_clear();
    reg_root();
    CHECK(!creg_load(reg_predef(HKEY_LOCAL_MACHINE), s, ns), what);
    CHECK(!creg_load(reg_predef(HKEY_USERS), u, nu), what);
    char *after = text();
    CHECK(!strcmp(before, after), what);
    /* every truncation and some damage: refused or partly read, never a crash */
    for (uint32_t cut = 0; cut < ns; cut += ns / 97 + 1) {
        uint8_t *t = malloc(cut ? cut : 1);
        memcpy(t, s, cut);
        reg_clear();
        reg_root();
        creg_load(reg_predef(HKEY_LOCAL_MACHINE), t, cut);
        free(t);
    }
    for (uint32_t i = 0x20; i < ns; i += ns / 211 + 7) {
        uint8_t *t = malloc(ns);
        memcpy(t, s, ns);
        t[i] ^= 0xA5;
        t[(i * 31) % ns] = 0xFF;
        reg_clear();
        reg_root();
        creg_load(reg_predef(HKEY_LOCAL_MACHINE), t, ns);
        free(t);
    }
    reg_clear();
    free(before);
    free(after);
    free(s);
    free(u);
}

int main(int argc, char **argv)
{
    static const char reg[] =
        "REGEDIT4\r\n\r\n"
        "[HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion]\r\n"
        "\"ProgramFilesDir\"=\"C:\\\\Program Files\"\r\n"
        "@=\"default\"\r\n"
        "\"Num\"=dword:0000002a\r\n"
        "\"Bin\"=hex:00,01,02,ff\r\n"
        "\"Exp\"=hex(2):25,57,49,4e,25,00\r\n"
        "\"Empty\"=\"\"\r\n\r\n"
        "[HKEY_LOCAL_MACHINE\\Software\\Empty]\r\n\r\n"
        "[HKEY_LOCAL_MACHINE\\Enum\\Root\\*PNPB003\\0000]\r\n"
        "\"Driver\"=\"MEDIA\\\\0000\"\r\n\r\n"
        "[HKEY_USERS\\.DEFAULT\\Control Panel\\Desktop]\r\n"
        "\"Wallpaper\"=\"(None)\"\r\n";
    reg_root();
    updates();
    CHECK(reg_load(reg, sizeof reg - 1) == 0, "REGEDIT4 text");
    /* many keys and values: several RGDB blocks */
    struct rkey *big = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Big", 1);
    for (int i = 0; i < 1500; i++) {
        char name[16], val[64];
        snprintf(name, sizeof name, "K%04d", i);
        snprintf(val, sizeof val, "value number %d with some text", i);
        struct rkey *k = reg_open(big, name, 1);
        reg_set_str(k, "S", val);
        reg_set_dword(k, "D", (uint32_t)i);
    }
    /* what the file format cannot hold is refused, and the largest things
     * it can hold survive the round trip below */
    struct rkey *lim = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Limits", 1);
    static char longname[300], data[0x10002];
    memset(longname, 'n', 256);
    memset(data, 'd', sizeof data);
    CHECK(reg_set(lim, longname, REG_BINARY, data, 4) == -2, "a value name of 256 characters");
    CHECK(!reg_open(lim, longname, 1) && !reg_path_ok(longname), "a key name of 256 characters");
    CHECK(reg_set(lim, "TooBig", REG_BINARY, data, 0x10000) == -2, "65536 bytes of data");
    data[0x10000] = 0;
    CHECK(reg_set(lim, "TooLong", REG_SZ, data, 0x10001) == -2, "a string of 65536 characters");
    CHECK(!reg_value(lim, "TooBig") && !reg_value(lim, "TooLong"), "refused values leave nothing");
    longname[255] = 0;
    CHECK(reg_path_ok(longname) && reg_open(lim, longname, 1), "a key name of 255 characters");
    CHECK(reg_set(lim, longname, REG_BINARY, data, 0xFFFF) == 0, "255 characters and 65535 bytes");
    data[0xFFFF] = 0;
    CHECK(reg_set(lim, "Str", REG_SZ, data, 0x10000) == 0, "a string of 65535 characters");
    uint32_t n;
    uint8_t *img = image(HKEY_LOCAL_MACHINE, &n);
    CHECK(img[0x10] > 1, "more than one RGDB block");
    CHECK(!memcmp(img, "CREG\0\0\1\0", 8), "CREG header");
    free(img);
    roundtrip("round trip");

    if (argc > 1) {                 /* a real Windows 98 SYSTEM.DAT */
        FILE *f = fopen(argv[1], "rb");
        CHECK(f != NULL, argv[1]);
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            uint8_t *b = malloc((size_t)sz);
            CHECK(fread(b, 1, (size_t)sz, f) == (size_t)sz, "read");
            fclose(f);
            reg_root();
            CHECK(!creg_load(reg_predef(HKEY_LOCAL_MACHINE), b, (uint32_t)sz), "real SYSTEM.DAT");
            CHECK(reg_str(reg_open_path("HKLM\\Software\\Microsoft\\Windows\\CurrentVersion", 0), "VersionNumber") != NULL,
                  "VersionNumber in the real SYSTEM.DAT");
            free(b);
            roundtrip("round trip of the real SYSTEM.DAT");
        }
    }
    CHECK(!live, "no outstanding allocations");
    if (fails)
        return 1;
    printf("cregtest: PASS\n");
    return 0;
}
