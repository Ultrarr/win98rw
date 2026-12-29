/* REGTEST.EXE - the registry from a Win32 program (MinGW, our MSVCRT.DLL
 * and ADVAPI32.DLL) on win98rw. Run after
 *   W32RUN REGEDIT /S REGTEST.REG
 *   W32RUN REGEDIT /E REGOUT.REG HKEY_LOCAL_MACHINE\Software\win98rw\Imported
 * it checks: the values the loader brought from SYSTEM.DAT and USER.DAT,
 * what REGEDIT imported and exported, creating, setting, querying,
 * enumerating and deleting keys and values, error codes, and that
 * RegFlushKey writes SYSTEM.DAT. Prints "REGTEST: PASS"; the exit code is
 * the number of the failed check. /T also sends the result line to the
 * QEMU debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <string.h>
#define TEST "REGTEST"
#include "lib/crt.h"
#include "lib/vendor.h"
#include "../common/vendor/registry.h"
#include "../w32/advapi32/writer.h"

static char sbuf[256];

/* Exercise the same guard without depending on when the disk yields. */
static CRITICAL_SECTION writer;
static HANDLE ready, finish;
static DWORD WINAPI abandon_writer(void *arg)
{
    if (!take_writer(&writer))
        return 1;
    SetEvent(ready);
    WaitForSingleObject(finish, 10000);
    return 0;                           /* exit in the middle of a save */
}

static void check_writer(void)
{
    InitializeCriticalSection(&writer);
    ready = CreateEventA(NULL, TRUE, FALSE, NULL);
    finish = CreateEventA(NULL, TRUE, FALSE, NULL);
    HANDLE h = CreateThread(NULL, 0, abandon_writer, NULL, 0, NULL);
    CHECK(66, ready && finish && h && !WaitForSingleObject(ready, 5000), "writer started", 0);
    CHECK(67, !take_writer(&writer), "live writer stays exclusive", 0);
    SetEvent(finish);
    CHECK(68, !WaitForSingleObject(h, 5000) && take_writer(&writer), "take over from dead writer", 0);
    CHECK(69, !take_writer(&writer) && writer.RecursionCount == 1, "recursive save refused", 0);
    LeaveCriticalSection(&writer);
    DeleteCriticalSection(&writer);
    CloseHandle(h);
    CloseHandle(ready);
    CloseHandle(finish);
}

static unsigned hive_call(unsigned fn, unsigned *args)
{
    unsigned b = (unsigned)args;
    return vendor(fn, &b, NULL, NULL, 0);
}

static int saved(const char *text)
{
    FILE *f = fopen("SYSTEM.DAT", "rb");
    if (!f)
        return 0;
    static char img[0x40000];
    size_t n = fread(img, 1, sizeof img, f), len = strlen(text);
    fclose(f);
    for (size_t i = 0; i + len <= n; i++)
        if (img[i] == *text && !memcmp(img + i, text, len))
            return 1;
    return 0;
}

/* An inaccessible staging file is not a full disk. A locked backup
 * must not cause the writer to delete the current hive either. */
static void check_backup(HKEY key)
{
    static const BYTE next[] = "regtest-backup-retry";
    const char *paths[] = { "SYSTEM.$$$", "SYSTEM.DA0", "SYSTEM.DAT" };
    for (int i = 0; i < 3; i++) {
        HANDLE h = CreateFileA(paths[i], GENERIC_READ | GENERIC_WRITE, 0, NULL,
                               i ? OPEN_EXISTING : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        CHECK(70, h != INVALID_HANDLE_VALUE, "lock hive staging, backup or current file", i);
        LONG r = RegSetValueExA(key, "Timing", 0, REG_SZ, next, sizeof next);
        CHECK(71, !r, "set pending hive value", r);
        r = RegFlushKey(key);
        CloseHandle(h);
        CHECK(72, r == ERROR_REGISTRY_IO_FAILED, "locked hive file blocks replacement", r);
        CHECK(73, GetFileAttributesA("SYSTEM.DA0") != INVALID_FILE_ATTRIBUTES &&
              saved("regtest-after-snapshot") && !saved((const char *)next), "previous hive and backup kept", i);
    }
    LONG r = RegFlushKey(key);
    CHECK(74, !r && saved((const char *)next), "successful retry after unlocking", r);
}

/* Pause a save between taking the image and acknowledging it. The
 * second write must still reach the disk on the next explicit flush. */
static void check_snapshot(HKEY key)
{
    static const BYTE late[] = "regtest-after-snapshot";
    DWORD n = 0, version = 0, dirty = 0;
    char dir[128];
    unsigned a[12] = { 0, 0, (unsigned)&n, (unsigned)&version };
    LONG r = RegSetValueExA(key, "Timing", 0, REG_SZ, (const BYTE *)"first", 6);
    CHECK(60, !r && vendor_have() && !hive_call(W98RW_REG_HIVE_IMAGE, a) && n, "image size", r);
    void *image = malloc(n);
    a[1] = (unsigned)image;
    CHECK(61, image && !hive_call(W98RW_REG_HIVE_SNAPSHOT, a), "take a snapshot", n);
    free(image);
    r = RegSetValueExA(key, "Timing", 0, REG_SZ, late, sizeof late);
    a[1] = version;
    CHECK(62, !r && !hive_call(W98RW_REG_HIVE_COMMIT, a), "acknowledge the old snapshot", r);
    a[0] = (unsigned)dir;
    a[1] = (unsigned)&dirty;
    CHECK(63, !hive_call(W98RW_REG_HIVE_INFO, a) && (dirty & 1), "new write still pending", dirty);
    r = RegFlushKey(key);
    CHECK(64, !r && !hive_call(W98RW_REG_HIVE_INFO, a) && !(dirty & 1), "flush new image", r);
    CHECK(65, saved("regtest-after-snapshot"), "late value in SYSTEM.DAT", 0);
}

static LONG qstr(HKEY root, const char *key, const char *name)
{
    HKEY k;
    LONG r = RegOpenKeyExA(root, key, 0, KEY_READ, &k);
    if (r)
        return r;
    DWORD type = 0, n = sizeof sbuf;
    sbuf[0] = 0;
    r = RegQueryValueExA(k, name, NULL, &type, (BYTE *)sbuf, &n);
    RegCloseKey(k);
    if (!r && type != REG_SZ)
        return -1;
    return r;
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "/T") || !strcmp(argv[i], "/t"))
            testmode = 1;
    printf("REGTEST: registry test running\n");
    HKEY k, k2, k3;
    LONG r;
    DWORD type, n, v, disp;
    BYTE b[64];

    /* 1-9: the hives the loader brought */
    r = qstr(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Preset", "Text");
    CHECK(1, !r && !strcmp(sbuf, "from SYSTEM.DAT"), "SYSTEM.DAT value", r);
    r = RegOpenKeyA(HKEY_LOCAL_MACHINE, "SOFTWARE\\WIN98RW\\preset", &k);    /* any case */
    CHECK(2, !r, "open preset key", r);
    n = sizeof v;
    r = RegQueryValueExA(k, "Number", NULL, &type, (BYTE *)&v, &n);
    CHECK(3, !r && type == REG_DWORD && n == 4 && v == 0x12345678, "dword from SYSTEM.DAT", v);
    n = sizeof b;
    r = RegQueryValueExA(k, "Bytes", NULL, &type, b, &n);
    CHECK(4, !r && type == REG_BINARY && n == 4 && b[0] == 0xDE && b[3] == 0xEF, "binary from SYSTEM.DAT", n);
    n = 2;
    r = RegQueryValueExA(k, "Text", NULL, &type, b, &n);
    CHECK(5, r == ERROR_MORE_DATA && n == 16, "small buffer: ERROR_MORE_DATA and the size", n);
    n = 0;
    r = RegQueryValueExA(k, "Text", NULL, NULL, NULL, &n);
    CHECK(6, !r && n == 16, "size query", n);
    r = RegQueryValueExA(k, "Missing", NULL, NULL, NULL, NULL);
    CHECK(7, r == ERROR_FILE_NOT_FOUND, "missing value", r);
    type = 0x77;
    n = sizeof b;
    r = RegQueryValueExA(k, "Missing", NULL, &type, b, &n);
    CHECK(7, r == ERROR_FILE_NOT_FOUND && type == REG_NONE && n == sizeof b, "a missing value clears the type", type);
    type = 0x77;
    n = 0;
    b[0] = 0x55;
    r = RegQueryValueExA(k, NULL, NULL, &type, b, &n);
    CHECK(7, !r && type == REG_SZ && n == 1 && b[0] == 0x55, "a default value never set, no room", n);
    n = sizeof b;
    r = RegQueryValueExA(k, "", NULL, &type, b, &n);
    CHECK(7, !r && n == 1 && !b[0], "a default value never set is an empty string", n);
    RegCloseKey(k);
    r = qstr(HKEY_CURRENT_USER, "Software\\win98rw", "UserPreset");
    CHECK(8, !r && !strcmp(sbuf, "from USER.DAT"), "USER.DAT value (HKCU = HKU\\.DEFAULT)", r);
    r = qstr(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion", "VersionNumber");
    CHECK(9, !r && !strcmp(sbuf, "4.10.2222"), "CurrentVersion", r);

    /* 10-14: what REGEDIT imported in the previous program */
    r = qstr(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Imported", "Path");
    CHECK(10, !r && !strcmp(sbuf, "C:\\GAMES\\\"QUAKE\""), "imported string with escapes", r);
    r = qstr(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Imported", NULL);
    CHECK(11, !r && !strcmp(sbuf, "default text"), "imported default value", r);
    r = RegOpenKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Imported", &k);
    n = sizeof b;
    r = r ? r : RegQueryValueExA(k, "Blob", NULL, &type, b, &n);
    CHECK(12, !r && type == REG_BINARY && n == 26 && b[25] == 0x19, "imported hex over two lines", n);
    RegCloseKey(k);
    r = qstr(HKEY_USERS, ".DEFAULT\\Software\\win98rw", "FromRegedit");
    CHECK(13, !r && !strcmp(sbuf, "yes"), "imported HKCU value", r);
    FILE *f = fopen("REGOUT.REG", "rb");
    CHECK(14, f != NULL, "REGEDIT /E wrote REGOUT.REG", 0);
    n = (DWORD)fread(sbuf, 1, sizeof sbuf - 1, f);
    sbuf[n] = 0;
    fclose(f);
    CHECK(15, !strncmp(sbuf, "REGEDIT4\r\n\r\n[HKEY_LOCAL_MACHINE\\Software\\win98rw\\Imported]\r\n@=\"default text\"\r\n"
                       "\"Path\"=\"C:\\\\GAMES\\\\\\\"QUAKE\\\"\"\r\n\"Count\"=dword:0000002a\r\n", 120),
          "exported text", n);

    /* 20-29: create, set, query */
    r = RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\win98rw\\Test\\Deep", 0, NULL, 0, KEY_ALL_ACCESS,
                        NULL, &k, &disp);
    CHECK(20, !r && disp == REG_CREATED_NEW_KEY, "create a new key", r);
    RegCloseKey(k);
    r = RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\win98rw\\Test", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, &disp);
    CHECK(21, !r && disp == REG_OPENED_EXISTING_KEY, "open an existing key with RegCreateKeyEx", disp);
    r = RegSetValueExA(k, "Str", 0, REG_SZ, (const BYTE *)"abc", 3);    /* no NUL given */
    n = sizeof b;
    r = r ? r : RegQueryValueExA(k, "Str", NULL, &type, b, &n);
    CHECK(22, !r && n == 4 && !strcmp((char *)b, "abc"), "a string gets its NUL", n);
    v = 7;
    r = RegSetValueExA(k, "Dw", 0, REG_DWORD, (BYTE *)&v, 4);
    v = 9;
    r = r ? r : RegSetValueExA(k, "Dw", 0, REG_DWORD, (BYTE *)&v, 4);  /* replace */
    r = r ? r : RegSetValueExA(k, NULL, 0, REG_SZ, (const BYTE *)"dflt", 5);
    CHECK(23, !r, "set values", r);
    n = sizeof sbuf;
    r = RegQueryValueA(k, NULL, sbuf, (PLONG)&n);
    CHECK(24, !r && !strcmp(sbuf, "dflt"), "RegQueryValue: default value", r);
    n = sizeof sbuf;
    r = RegQueryValueA(k, "Deep", sbuf, (PLONG)&n);
    CHECK(25, !r && !sbuf[0] && n == 1, "RegQueryValue: no default value reads as \"\"", n);
    r = RegSetValueA(k, "Other", REG_SZ, "via RegSetValue", 0);
    r = r ? r : qstr(k, "Other", NULL);
    CHECK(26, !r && !strcmp(sbuf, "via RegSetValue"), "RegSetValue creates the subkey", r);

    /* 30-39: enumerate and query info */
    DWORD subs = 0, maxsub = 0, vals = 0, maxname = 0, maxdata = 0;
    r = RegQueryInfoKeyA(k, NULL, NULL, NULL, &subs, &maxsub, NULL, &vals, &maxname, &maxdata, NULL, NULL);
    CHECK(30, !r && subs == 2 && maxsub == 5 && vals == 3 && maxname == 3 && maxdata == 5, "RegQueryInfoKey", vals);
    char name[32];
    r = RegEnumKeyA(k, 0, name, sizeof name);
    CHECK(31, !r && !strcmp(name, "Deep"), "first subkey, in creation order", r);
    n = sizeof name;
    r = RegEnumKeyExA(k, 1, name, &n, NULL, NULL, NULL, NULL);
    CHECK(32, !r && !strcmp(name, "Other") && n == 5, "RegEnumKeyEx", n);
    r = RegEnumKeyA(k, 2, name, sizeof name);
    CHECK(33, r == ERROR_NO_MORE_ITEMS, "end of the subkeys", r);
    n = sizeof name;
    DWORD dn = sizeof b;
    r = RegEnumValueA(k, 1, name, &n, NULL, &type, b, &dn);
    CHECK(34, !r && !strcmp(name, "Dw") && n == 2 && type == REG_DWORD && dn == 4 && b[0] == 9, "RegEnumValue", r);
    n = sizeof name;
    r = RegEnumValueA(k, 3, name, &n, NULL, NULL, NULL, NULL);
    CHECK(35, r == ERROR_NO_MORE_ITEMS, "end of the values", r);

    /* 40-49: delete */
    r = RegDeleteValueA(k, "Str");
    CHECK(40, !r, "delete a value", r);
    r = RegDeleteValueA(k, "Str");
    CHECK(41, r == ERROR_FILE_NOT_FOUND, "delete it again", r);
    r = RegOpenKeyA(k, "Deep", &k2);
    CHECK(42, !r, "open a subkey", r);
    r = RegCreateKeyA(k2, "Deeper", &k3);
    CHECK(43, !r, "create below it", r);
    r = RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\win98rw\\Test\\Deep");
    CHECK(44, !r, "delete a key with a subkey (9x deletes the subtree)", r);
    r = RegSetValueExA(k3, "x", 0, REG_SZ, (const BYTE *)"y", 2);
    CHECK(45, r != ERROR_SUCCESS, "a handle to a deleted key fails", r);
    r = RegOpenKeyA(k, "Deep", &k2);
    CHECK(46, r == ERROR_FILE_NOT_FOUND, "the deleted key is gone", r);
    r = RegCloseKey((HKEY)0x12345678);
    CHECK(47, r == ERROR_BADKEY, "a made-up handle", r);
    r = RegQueryValueExA((HKEY)0xC0001000, "x", NULL, NULL, NULL, NULL);
    CHECK(48, r == ERROR_BADKEY, "a kernel address as handle", r);
    type = 0x77;
    r = RegQueryValueExA((HKEY)0x12345678, "x", NULL, &type, NULL, NULL);
    CHECK(48, r == ERROR_BADKEY && type == REG_NONE, "a wrong handle clears the type", type);
    RegCloseKey(k);

    /* 50-52: RegFlushKey writes SYSTEM.DAT and USER.DAT */
    r = RegCreateKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Flushed", &k);
    r = r ? r : RegSetValueExA(k, "When", 0, REG_SZ, (const BYTE *)"REGTEST", 8);
    r = r ? r : RegFlushKey(k);
    CHECK(50, !r, "RegFlushKey", r);
    RegCloseKey(k);
    f = fopen("SYSTEM.DAT", "rb");
    n = f ? (DWORD)fread(b, 1, 8, f) : 0;
    if (f) {
        fseek(f, 0, SEEK_END);
        v = (DWORD)ftell(f);
        fclose(f);
    }
    CHECK(51, n == 8 && !memcmp(b, "CREG\0\0\1\0", 8) && v > 512, "SYSTEM.DAT written", v);
    f = fopen("SYSTEM.DA0", "rb");
    CHECK(52, f != NULL, "the old SYSTEM.DAT kept as SYSTEM.DA0", 0);
    fclose(f);

    char user[32];
    n = sizeof user;
    CHECK(53, GetUserNameA(user, &n) && n == strlen(user) + 1, "GetUserNameA", n);

    /* 54: one registry: what DRVINST installed before (test image) is in
     * the kernel's registry, not in a file of its own */
    n = sizeof user;
    r = RegOpenKeyA(HKEY_LOCAL_MACHINE, "Enum\\ROOT\\W98RW0001\\0000", &k);
    r = r ? r : RegQueryValueExA(k, "Driver", NULL, NULL, (BYTE *)user, &n);
    CHECK(54, !r && !strcmp(user, "MEDIA\\0001"), "DRVINST's driver key in the live registry", r);
    if (!r)
        RegCloseKey(k);
    f = fopen("SYSTEM.REG", "rb");
    CHECK(55, f == NULL, "no SYSTEM.REG next to the hives", 0);

    /* 56-58: what the hive file cannot hold is refused; what it can hold
     * comes back after a flush */
    static char longname[300];
    static BYTE big[0x10000], back[0x10000];
    memset(longname, 'n', 256);
    for (v = 0; v < sizeof big; v++)
        big[v] = (BYTE)(v * 7 + 1);
    r = RegCreateKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Limits", &k);
    CHECK(56, !r, "a key for the limits", r);
    r = RegSetValueExA(k, longname, 0, REG_BINARY, big, 4);
    CHECK(56, r == ERROR_INVALID_PARAMETER, "a value name of 256 characters", r);
    r = RegCreateKeyA(k, longname, &k2);
    CHECK(56, r == ERROR_INVALID_PARAMETER, "a key name of 256 characters", r);
    r = RegSetValueExA(k, "TooBig", 0, REG_BINARY, big, 0x10000);
    CHECK(56, r == ERROR_INVALID_PARAMETER, "65536 bytes of data", r);
    r = RegSetValueExA(k, "Big", 0, REG_BINARY, big, 60000);
    r = r ? r : RegFlushKey(k);
    CHECK(57, !r, "60000 bytes of data, flushed", r);
    n = sizeof back;
    r = RegQueryValueExA(k, "Big", NULL, &type, back, &n);
    CHECK(58, !r && type == REG_BINARY && n == 60000 && !memcmp(big, back, n), "the large value read back", r);
    r = RegDeleteValueA(k, "Big");
    CHECK(58, !r, "delete the large value", r);

    check_snapshot(k);
    check_backup(k);
    check_writer();

    /* 59: a change reaches the disk by itself, a few seconds later */
    r = RegSetValueExA(k, "Lazy", 0, REG_SZ, (const BYTE *)"written-without-a-flush", 24);
    CHECK(59, !r, "set a value", r);
    RegCloseKey(k);
    int found = 0;
    for (int tries = 0; tries < 80 && !found; tries++) {
        Sleep(100);
        found = saved("written-without-a-flush");
    }
    CHECK(59, found, "a changed value written to SYSTEM.DAT without RegFlushKey", 0);

    const char *ok = "REGTEST: PASS\r\n";
    fputs(ok, stdout);
    dbgcon(ok);
    return 0;
}
