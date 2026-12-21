/* DEVPROBE.EXE - what Windows 98 and win98rw record for the display
 * adapter: EnumDisplayDevicesA, the hardware keys below HKLM\Enum whose
 * class is Display (or whose compatible ids name a PCI display class), the
 * driver keys below HKLM\System\CurrentControlSet\Services\Class\Display
 * and the Configuration Manager's dynamic keys that point at a display
 * hardware key. Values are printed sorted by name, so that the logs of the
 * two systems can be compared line by line. The log goes to
 * C:\DEVPROBE.LOG (appended) and the emulator debug console (port E9h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

static HANDLE log_file;
static char line[600];

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
        FlushFileBuffers(log_file);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int same(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b))
        a++, b++;
    return lower(*a) == lower(*b);
}

/* s contains t, ignoring case */
static int has(const char *s, DWORD n, const char *t)
{
    int l = lstrlenA(t);
    for (DWORD i = 0; i + l <= n; i++) {
        int k = 0;
        while (k < l && lower(s[i + k]) == lower(t[k]))
            k++;
        if (k == l)
            return 1;
    }
    return 0;
}

#define MAXV 64
struct val { char name[64]; DWORD type, len; BYTE data[260]; };
static struct val vals[MAXV];

static int cmp_name(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b))
        a++, b++;
    return lower(*a) - lower(*b);
}

/* the values of k, sorted by name */
static int read_values(HKEY k)
{
    int n = 0;
    for (DWORD i = 0; n < MAXV && i < 200; i++) {
        struct val *v = &vals[n];
        DWORD nn = sizeof v->name, nd = sizeof v->data - 1;
        LONG r = RegEnumValueA(k, i, v->name, &nn, NULL, &v->type, v->data, &nd);
        if (r == ERROR_NO_MORE_ITEMS)
            break;
        if (r && r != ERROR_MORE_DATA)
            continue;
        v->len = nd;
        v->data[nd < sizeof v->data ? nd : sizeof v->data - 1] = 0;
        int j = n++;
        struct val t = *v;
        while (j > 0 && cmp_name(vals[j - 1].name, t.name) > 0) {
            vals[j] = vals[j - 1];
            j--;
        }
        vals[j] = t;
    }
    return n;
}

static void print_values(const char *path, int n)
{
    for (int i = 0; i < n; i++) {
        struct val *v = &vals[i];
        int l = wsprintfA(line, "DEVPROBE: %s\\%s =", path, v->name[0] ? v->name : "@");
        if (v->type == REG_SZ)
            wsprintfA(line + l, " \"%s\"", (char *)v->data);
        else if (v->type == REG_DWORD && v->len == 4)
            wsprintfA(line + l, " dword %08lx", *(DWORD *)v->data);
        else {
            l += wsprintfA(line + l, " t%lu n%lu", v->type, v->len);
            for (DWORD j = 0; j < v->len && j < 32; j++)
                l += wsprintfA(line + l, " %02x", v->data[j]);
        }
        note(line);
    }
}

static void dump_key(HKEY root, const char *rname, const char *path, int depth)
{
    HKEY k;
    char full[400], name[128], sub[400];
    if (RegOpenKeyExA(root, path, 0, KEY_READ, &k))
        return;
    wsprintfA(full, "%s\\%s", rname, path);
    print_values(full, read_values(k));
    for (DWORD i = 0; depth > 0 && i < 64 && !RegEnumKeyA(k, i, name, sizeof name); i++)
        if (lstrlenA(path) + lstrlenA(name) + 2 < (int)sizeof sub) {
            wsprintfA(sub, "%s\\%s", path, name);
            dump_key(root, rname, sub, depth - 1);
        }
    RegCloseKey(k);
}

/* is the hardware key a display adapter's? */
static int display_hw(HKEY k)
{
    char b[260];
    DWORD t, n = sizeof b - 1;
    if (!RegQueryValueExA(k, "Class", NULL, &t, (BYTE *)b, &n) && t == REG_SZ) {
        b[n] = 0;
        if (same(b, "Display"))
            return 1;
    }
    n = sizeof b - 1;
    if (!RegQueryValueExA(k, "CompatibleIDs", NULL, &t, (BYTE *)b, &n) && has(b, n, "CC_03"))
        return 1;
    n = sizeof b - 1;
    return !RegQueryValueExA(k, "HardwareID", NULL, &t, (BYTE *)b, &n) && has(b, n, "CC_03");
}

static void enum_keys(void)
{
    HKEY e, b, d, k;
    char bus[64], dev[160], inst[96], path[400];
    int found = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Enum", 0, KEY_READ, &e)) {
        note("DEVPROBE: no HKLM\\Enum");
        return;
    }
    for (DWORD i = 0; !RegEnumKeyA(e, i, bus, sizeof bus); i++) {
        if (RegOpenKeyExA(e, bus, 0, KEY_READ, &b))
            continue;
        for (DWORD j = 0; !RegEnumKeyA(b, j, dev, sizeof dev); j++) {
            if (RegOpenKeyExA(b, dev, 0, KEY_READ, &d))
                continue;
            for (DWORD m = 0; !RegEnumKeyA(d, m, inst, sizeof inst); m++) {
                if (RegOpenKeyExA(d, inst, 0, KEY_READ, &k))
                    continue;
                if (display_hw(k)) {
                    wsprintfA(path, "HKLM\\Enum\\%s\\%s\\%s", bus, dev, inst);
                    print_values(path, read_values(k));
                    found++;
                }
                RegCloseKey(k);
            }
            RegCloseKey(d);
        }
        RegCloseKey(b);
    }
    RegCloseKey(e);
    wsprintfA(line, "DEVPROBE: %d display hardware keys", found);
    note(line);
}

/* HKEY_DYN_DATA\Config Manager\Enum\<node>: HardWareKey, Problem, Status */
static void dyn_keys(void)
{
    HKEY e, k;
    char node[32], hw[260], path[96];
    if (RegOpenKeyExA(HKEY_DYN_DATA, "Config Manager\\Enum", 0, KEY_READ, &e)) {
        note("DEVPROBE: no Config Manager\\Enum");
        return;
    }
    for (DWORD i = 0; i < 512 && !RegEnumKeyA(e, i, node, sizeof node); i++) {
        if (RegOpenKeyExA(e, node, 0, KEY_READ, &k))
            continue;
        DWORD t, n = sizeof hw - 1;
        if (!RegQueryValueExA(k, "HardWareKey", NULL, &t, (BYTE *)hw, &n) && t == REG_SZ) {
            hw[n] = 0;
            char ek[300];
            HKEY h;
            wsprintfA(ek, "Enum\\%s", hw);
            if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, ek, 0, KEY_READ, &h)) {
                int disp = display_hw(h);
                RegCloseKey(h);
                if (disp) {
                    /* the node handle differs between boots and systems */
                    wsprintfA(path, "HKDD\\Config Manager\\Enum\\<node>");
                    print_values(path, read_values(k));
                }
            }
        }
        RegCloseKey(k);
    }
    RegCloseKey(e);
}

/* EnumDisplayDevicesA with an adapter's name: its monitors on Windows 2000
 * and later (H05: what Windows 98 SE gives) */
static void monitors(const char *adapter)
{
    for (DWORD i = 0; i < 4; i++) {
        struct { DWORD cb; char name[32], string[128]; DWORD flags; char id[128], key[128]; } d;
        memset(&d, 0, sizeof d);
        d.cb = sizeof d;
        SetLastError(0);
        if (!EnumDisplayDevicesA(adapter, i, (void *)&d, 0)) {
            wsprintfA(line, "DEVPROBE: EnumDisplayDevices \"%s\" %lu: FALSE, error %lu", adapter, i, GetLastError());
            note(line);
            break;
        }
        d.name[31] = d.string[127] = d.id[127] = d.key[127] = 0;
        wsprintfA(line, "DEVPROBE: EnumDisplayDevices \"%s\" %lu: \"%s\" \"%s\" flags %lx id \"%s\" key \"%s\"",
                  adapter, i, d.name, d.string, d.flags, d.id, d.key);
        note(line);
    }
}

static void display_devices(void)
{
    for (DWORD i = 0; i < 4; i++) {
        struct { DWORD cb; char name[32], string[128]; DWORD flags; char id[128], key[128]; } d;
        memset(&d, 0, sizeof d);
        d.cb = sizeof d;
        if (!EnumDisplayDevicesA(NULL, i, (void *)&d, 0)) {
            wsprintfA(line, "DEVPROBE: EnumDisplayDevices %lu: FALSE", i);
            note(line);
            break;
        }
        d.name[31] = d.string[127] = d.id[127] = d.key[127] = 0;
        wsprintfA(line, "DEVPROBE: EnumDisplayDevices %lu: \"%s\" \"%s\" flags %lx id \"%s\" key \"%s\"",
                  i, d.name, d.string, d.flags, d.id, d.key);
        note(line);
        char adapter[32];
        lstrcpynA(adapter, d.name, sizeof adapter);
        monitors(adapter);
    }
    /* a name that is no adapter's (Windows 2000 and later fail it) */
    monitors("\\\\.\\DISPLAY");
}

void __stdcall start(void)
{
    log_file = CreateFileA("C:\\DEVPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (log_file == INVALID_HANDLE_VALUE)
        log_file = NULL;
    else
        SetFilePointer(log_file, 0, NULL, FILE_END);
    OSVERSIONINFOA v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    GetVersionExA(&v);
    wsprintfA(line, "DEVPROBE: start, Windows %lu.%lu.%lu", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber & 0xFFFF);
    note(line);
    display_devices();
    enum_keys();
    dump_key(HKEY_LOCAL_MACHINE, "HKLM", "System\\CurrentControlSet\\Services\\Class\\Display", 3);
    dyn_keys();
    note("DEVPROBE: done");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(0);
}
