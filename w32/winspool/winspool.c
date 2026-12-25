/* WINSPOOL.DRV for win98rw: the print spooler of a machine without a
 * printer. Printing is not part of the system; every call answers as
 * Windows 98 SE's does where no printer is installed, so a program finds
 * that out the way it expects to (docs/cleanroom/no-printer.md). The
 * functions that only report "not implemented" are in stub98.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include "../lib/mini.h"
#include <stddef.h>

#ifndef ERROR_UNKNOWN_PRINTER_DRIVER
#define ERROR_UNKNOWN_PRINTER_DRIVER 1797
#endif
#ifndef ERROR_UNKNOWN_PRINTPROCESSOR
#define ERROR_UNKNOWN_PRINTPROCESSOR 1798
#endif

#define ENUM_DEFAULT 0x01               /* PRINTER_ENUM_xxx */
#define ENUM_NAME    0x08
#define ENUM_REMOTE  0x10
#define ENUM_CONTAINER_ICON 0x18000     /* PRINTER_ENUM_CONTAINER | PRINTER_ENUM_ICON1 */

static BOOL fail(DWORD e)
{
    SetLastError(e);
    return FALSE;
}

static BOOL ok(void)
{
    SetLastError(0);
    return TRUE;
}

static BOOL none(LPDWORD need, LPDWORD ret)
{
    if (need) *need = 0;
    if (ret) *ret = 0;
    return TRUE;
}

/* ------------------------------------------------------ lists of strings
 * The spooler's lists are an array of structures with the strings they
 * point to behind it, all in the caller's buffer. An entry here is its
 * words, of which those that `text` has a bit for are strings. */
struct list {
    const DWORD *words;                 /* n * per of them */
    unsigned n, per, text;
};
#define TEXT_AT(s) ((DWORD)(s))

static BOOL give(const struct list *l, LPBYTE buf, DWORD size, LPDWORD need, LPDWORD ret)
{
    unsigned all = l->n * l->per;
    DWORD want = all * 4;
    for (unsigned i = 0; i < all; i++)
        if (l->text >> i % l->per & 1)
            want += (DWORD)lstrlenA((LPCSTR)l->words[i]) + 1;
    none(need, ret);
    if (need)
        *need = want;
    if (size < want || !buf)
        return fail(ERROR_INSUFFICIENT_BUFFER);
    DWORD *out = (DWORD *)buf;
    LPSTR s = (LPSTR)(out + all);
    for (unsigned i = 0; i < all; i++) {
        out[i] = l->words[i];
        if (l->text >> i % l->per & 1) {
            lstrcpyA(s, (LPCSTR)l->words[i]);
            out[i] = (DWORD)s;
            s += lstrlenA(s) + 1;
        }
    }
    if (ret)
        *ret = l->n;
    return ok();
}

/* --------------------------------------------------------- the printers */

EXPORT BOOL WINAPI EnumPrintersA(DWORD flags, LPSTR name, DWORD level, LPBYTE buf, DWORD n, LPDWORD need, LPDWORD ret)
{
    if (level == 4)                     /* Windows NT's */
        return fail(ERROR_NOT_SUPPORTED);
    none(need, ret);
    if (level != 1 && level != 2 && level != 5)
        return fail(ERROR_INVALID_LEVEL);
    if (flags & (ENUM_DEFAULT | ENUM_REMOTE))
        return fail(ERROR_INVALID_NAME);
    if (flags == ENUM_NAME && level == 1 && (!name || !*name)) {
        /* the places that could have printers: this computer */
        const DWORD local[4] = { ENUM_CONTAINER_ICON, TEXT_AT("Windows 95 Local Printers"),
                                 TEXT_AT("Windows 95 Local Print Provider"), TEXT_AT("Locally connected Printers") };
        const struct list l = { local, 1, 4, 0xE };
        return give(&l, buf, n, need, ret);
    }
    return ok();
}

EXPORT BOOL WINAPI OpenPrinterA(LPSTR name, LPHANDLE h, LPVOID d) { return fail(ERROR_INVALID_PARAMETER); }

/* no handle is ever a printer's */
static BOOL no_printer(void) { return fail(ERROR_INVALID_HANDLE); }

EXPORT BOOL WINAPI ClosePrinter(HANDLE h) { return no_printer(); }
EXPORT BOOL WINAPI DeletePrinter(HANDLE h) { return no_printer(); }
EXPORT BOOL WINAPI AbortPrinter(HANDLE h) { return no_printer(); }
EXPORT BOOL WINAPI EndDocPrinter(HANDLE h) { return no_printer(); }
EXPORT BOOL WINAPI StartPagePrinter(HANDLE h) { return no_printer(); }
EXPORT BOOL WINAPI EndPagePrinter(HANDLE h) { return no_printer(); }
EXPORT BOOL WINAPI PrinterProperties(HWND w, HANDLE h) { return no_printer(); }
EXPORT BOOL WINAPI ScheduleJob(HANDLE h, DWORD job) { return no_printer(); }
EXPORT BOOL WINAPI SetPrinterA(HANDLE h, DWORD l, LPBYTE b, DWORD cmd) { return no_printer(); }
EXPORT BOOL WINAPI SetJobA(HANDLE h, DWORD job, DWORD l, LPBYTE b, DWORD cmd) { return no_printer(); }

EXPORT DWORD WINAPI StartDocPrinterA(HANDLE h, DWORD level, LPBYTE d)
{
    return level == 1 && d ? no_printer() : fail(ERROR_INVALID_LEVEL);
}
EXPORT BOOL WINAPI AddJobA(HANDLE h, DWORD level, LPBYTE b, DWORD n, LPDWORD need)
{
    return level == 1 ? no_printer() : fail(ERROR_INVALID_LEVEL);
}
EXPORT BOOL WINAPI WritePrinter(HANDLE h, LPVOID b, DWORD n, LPDWORD w)
{
    none(w, NULL);
    return no_printer();
}
EXPORT BOOL WINAPI ReadPrinter(HANDLE h, LPVOID b, DWORD n, LPDWORD r)
{
    none(r, NULL);
    return no_printer();
}
EXPORT BOOL WINAPI GetPrinterA(HANDLE h, DWORD l, LPBYTE b, DWORD n, LPDWORD need)
{
    none(need, NULL);
    return no_printer();
}
EXPORT BOOL WINAPI GetPrinterDriverA(HANDLE h, LPSTR env, DWORD l, LPBYTE b, DWORD n, LPDWORD need)
{
    none(need, NULL);
    return no_printer();
}
EXPORT BOOL WINAPI GetJobA(HANDLE h, DWORD job, DWORD l, LPBYTE b, DWORD n, LPDWORD need)
{
    none(need, NULL);
    return no_printer();
}
EXPORT BOOL WINAPI EnumJobsA(HANDLE h, DWORD first, DWORD n, DWORD l, LPBYTE b, DWORD cb, LPDWORD need, LPDWORD ret)
{
    none(need, ret);
    return no_printer();
}

/* These two return an error code, and Windows 98 returns success for a
 * handle that is not a printer's too. There is no data: 0 bytes. */
EXPORT DWORD WINAPI GetPrinterDataA(HANDLE h, LPSTR value, LPDWORD type, LPBYTE b, DWORD n, LPDWORD need)
{
    none(need, NULL);
    SetLastError(0);
    return 0;
}
EXPORT DWORD WINAPI SetPrinterDataA(HANDLE h, LPSTR value, DWORD type, LPBYTE b, DWORD n)
{
    SetLastError(0);
    return 0;
}

EXPORT LONG WINAPI DocumentPropertiesA(HWND w, HANDLE h, LPSTR name, PDEVMODEA out, PDEVMODEA in, DWORD mode)
{
    return -1;
}
EXPORT LONG WINAPI AdvancedDocumentPropertiesA(HWND w, HANDLE h, LPSTR name, PDEVMODEA out, PDEVMODEA in)
{
    no_printer();
    return -1;
}
/* exported as DeviceCapabilitiesA: GDI headers declare that name too */
__asm__(".section .drectve\n.ascii \" -export:DeviceCapabilitiesA=dev_caps@20\"\n.text");
int WINAPI dev_caps(LPCSTR dev, LPCSTR port, WORD cap, LPSTR out, const DEVMODEA *dm) { return -1; }

/* --------------------------------------------------- ports and monitors */

/* the ports printers could use: a file and the ports the machine has */
EXPORT BOOL WINAPI EnumPortsA(LPSTR name, DWORD level, LPBYTE buf, DWORD n, LPDWORD need, LPDWORD ret)
{
    enum { MAX_PORTS = 1 + 4 + 3, WORDS2 = 5 };
    static const char ports[MAX_PORTS][6] = { "FILE:", "COM1:", "COM2:", "COM3:", "COM4:", "LPT1:", "LPT2:", "LPT3:" };
    DWORD w[MAX_PORTS * WORDS2];        /* PORT_INFO_2: port, monitor, description, type, reserved */
    unsigned k = 0;
    if (level != 1 && level != 2) {
        none(need, ret);
        return ok();
    }
    for (int i = 0; i < MAX_PORTS; i++) {
        char dev[6], to[8];
        lstrcpynA(dev, ports[i], 5);
        if (i && !QueryDosDeviceA(dev, to, sizeof to))
            continue;
        w[k++] = TEXT_AT(ports[i]);
        if (level == 1)
            continue;
        w[k++] = TEXT_AT("Local Port");
        w[k++] = TEXT_AT(!i ? "Creates a file on disk" : *dev == 'C' ? "Communications Port" : "Printer Port");
        w[k++] = i ? 3 : 1;             /* PORT_TYPE_WRITE, for a real port PORT_TYPE_READ too */
        w[k++] = 0;
    }
    const struct list l = { w, level == 1 ? k : k / WORDS2, level == 1 ? 1 : WORDS2, 7 };
    return give(&l, buf, n, need, ret);
}

EXPORT BOOL WINAPI EnumMonitorsA(LPSTR name, DWORD level, LPBYTE buf, DWORD n, LPDWORD need, LPDWORD ret)
{
    if (level != 1) {
        none(need, ret);
        return fail(ERROR_INVALID_LEVEL);
    }
    const DWORD local = TEXT_AT("Local Port");
    const struct list l = { &local, 1, 1, 1 };
    return give(&l, buf, n, need, ret);
}

EXPORT BOOL WINAPI AddPortA(LPSTR name, HWND w, LPSTR monitor) { return fail(ERROR_INVALID_PARAMETER); }
EXPORT BOOL WINAPI ConfigurePortA(LPSTR name, HWND w, LPSTR port) { return fail(ERROR_INVALID_PARAMETER); }
EXPORT BOOL WINAPI DeletePortA(LPSTR name, HWND w, LPSTR port) { return fail(ERROR_INVALID_PARAMETER); }

/* ------------------------------------------ drivers and print processors
 * None can be added: Windows 98 takes them (measured only without
 * arguments); here an installer is told that its files are refused. */
static BOOL add(BOOL level_ok) { return fail(level_ok ? ERROR_ACCESS_DENIED : ERROR_INVALID_LEVEL); }

EXPORT BOOL WINAPI AddMonitorA(LPSTR name, DWORD level, LPBYTE m) { return add(level == 2); }
EXPORT BOOL WINAPI AddPrintProvidorA(LPSTR name, DWORD level, LPBYTE p) { return add(level == 1); }
EXPORT BOOL WINAPI AddPrinterDriverA(LPSTR name, DWORD level, LPBYTE d) { return add(level == 2 || level == 3); }
EXPORT HANDLE WINAPI AddPrinterA(LPSTR name, DWORD level, LPBYTE p)
{
    fail(level == 2 ? ERROR_UNKNOWN_PRINTER_DRIVER : ERROR_INVALID_LEVEL);
    return NULL;
}
EXPORT BOOL WINAPI AddPrintProcessorA(LPSTR name, LPSTR env, LPSTR path, LPSTR p) { return fail(ERROR_INVALID_NAME); }
EXPORT BOOL WINAPI DeleteMonitorA(LPSTR name, LPSTR env, LPSTR m) { return fail(ERROR_INVALID_NAME); }
EXPORT BOOL WINAPI DeletePrintProcessorA(LPSTR name, LPSTR env, LPSTR p) { return fail(ERROR_INVALID_NAME); }
EXPORT BOOL WINAPI DeletePrintProvidorA(LPSTR name, LPSTR env, LPSTR p) { return fail(ERROR_INVALID_NAME); }
EXPORT BOOL WINAPI DeletePrinterDriverA(LPSTR name, LPSTR env, LPSTR d) { return fail(ERROR_UNKNOWN_PRINTER_DRIVER); }

EXPORT BOOL WINAPI EnumPrinterDriversA(LPSTR name, LPSTR env, DWORD level, LPBYTE buf, DWORD n, LPDWORD need, LPDWORD ret)
{
    none(need, ret);
    return level >= 1 && level <= 3 ? ok() : fail(ERROR_INVALID_LEVEL);
}

EXPORT BOOL WINAPI EnumPrintProcessorsA(LPSTR name, LPSTR env, DWORD level, LPBYTE buf, DWORD n, LPDWORD need, LPDWORD ret)
{
    if (!need || !ret)
        return fail(ERROR_OUTOFMEMORY);
    if (level != 1) {
        none(need, ret);
        return fail(ERROR_INVALID_LEVEL);
    }
    const DWORD p = TEXT_AT("WinPrint");
    const struct list l = { &p, 1, 1, 1 };
    return give(&l, buf, n, need, ret);
}

EXPORT BOOL WINAPI EnumPrintProcessorDatatypesA(LPSTR name, LPSTR proc, DWORD level, LPBYTE buf, DWORD n,
                                                LPDWORD need, LPDWORD ret)
{
    none(need, ret);
    if (level != 1)
        return fail(ERROR_INVALID_LEVEL);
    if (!proc || lstrcmpiA(proc, "WinPrint"))
        return fail(ERROR_UNKNOWN_PRINTPROCESSOR);
    const DWORD t[2] = { TEXT_AT("RAW"), TEXT_AT("EMF") };
    const struct list l = { t, 2, 1, 1 };
    return give(&l, buf, n, need, ret);
}

/* both directories are the system directory */
static BOOL system_dir(LPBYTE buf, DWORD size, LPDWORD need)
{
    char dir[MAX_PATH];
    DWORD want = GetSystemDirectoryA(dir, sizeof dir) + 1;
    if (need)
        *need = want;
    if (!buf || size < want)
        return fail(ERROR_INSUFFICIENT_BUFFER);
    lstrcpyA((LPSTR)buf, dir);
    return ok();
}
EXPORT BOOL WINAPI GetPrinterDriverDirectoryA(LPSTR name, LPSTR env, DWORD level, LPBYTE buf, DWORD n, LPDWORD need)
{
    return system_dir(buf, n, need);
}
EXPORT BOOL WINAPI GetPrintProcessorDirectoryA(LPSTR name, LPSTR env, DWORD level, LPBYTE buf, DWORD n, LPDWORD need)
{
    return system_dir(buf, n, need);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
