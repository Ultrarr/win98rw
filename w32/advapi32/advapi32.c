/* ADVAPI32.DLL for win98rw: the registry (Reg*A) and the few other calls
 * Windows 98's ADVAPI32 answers.
 *
 * The registry itself is in the kernel (kernel/regapi.c), shared with the
 * VxDs; it is reached through the DPMI host's vendor entry point
 * (INT 2Fh AX=168Ah, "W98RW"). A changed hive is written back to
 * SYSTEM.DAT or USER.DAT two seconds after the last change, or ten after
 * the first when a program keeps writing (from the
 * first program that waits for messages then), when a program that uses
 * the registry ends, and by RegFlushKey: the kernel hands over the file
 * image, this DLL writes it (the old file is kept as SYSTEM.DA0 /
 * USER.DA0, like Windows 98's backup). So a setting survives the power
 * switch soon after it was made, not only an orderly exit.
 *
 * The Unicode registry calls and the NT security calls fail with
 * ERROR_CALL_NOT_IMPLEMENTED, as they do on Windows 98.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#define _ADVAPI32_
#include <windows.h>
#include "../lib/vendor.h"
#include "../../common/vendor/registry.h"

#define EXPORT __declspec(dllexport)
typedef unsigned int u32;

/* ------------------------------------------------- the kernel's API */

/* the registry calls of the vendor API (kernel/regapi.c):
 * fn with up to 12 dword arguments; a Win32 error code */
static LONG kcall(u32 fn, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6, u32 a7,
                  u32 a8, u32 a9, u32 a10, u32 a11)
{
    u32 args[12] = { a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11 }, b = (u32)args;
    if (!vendor_have())
        return ERROR_CALL_NOT_IMPLEMENTED;
    return (LONG)vendor(fn, &b, NULL, NULL, 0);
}
#define K(fn, ...) kcall_n(fn, __VA_ARGS__, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
#define kcall_n(fn, a, b, c, d, e, f, g, h, i, j, k, l, ...) \
    kcall(fn, (u32)(a), (u32)(b), (u32)(c), (u32)(d), (u32)(e), (u32)(f), (u32)(g), (u32)(h), \
          (u32)(i), (u32)(j), (u32)(k), (u32)(l))

/* ------------------------------------------------------ saving hives */

static void copy(char *d, const char *s) { while ((*d++ = *s++)) ; }
static unsigned slen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }

static BOOL write_file(const char *path, const void *buf, DWORD n)
{
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return FALSE;
    DWORD put = 0;
    BOOL ok = WriteFile(h, buf, n, &put, NULL) && put == n;
    if (!CloseHandle(h))
        ok = FALSE;
    return ok;
}

static void plain(const char *path)  /* Windows 98 marks its hives read-only */
{
    static BOOL (WINAPI *set_attr)(LPCSTR, DWORD);
    static int looked;
    if (!looked) {
        looked = 1;
        set_attr = (BOOL (WINAPI *)(LPCSTR, DWORD))(void *)GetProcAddress(GetModuleHandleA("KERNEL32"), "SetFileAttributesA");
    }
    if (set_attr)
        set_attr(path, FILE_ATTRIBUTE_NORMAL);
}

static LONG save_hive(const char *dir, u32 hive)
{
    static const char *const base[2] = { "SYSTEM", "USER" };
    char tmp[160], dat[160], old[160];
    unsigned n = slen(dir);
    if (n + 12 > sizeof tmp)
        return ERROR_BADDB;
    copy(tmp, dir); copy(tmp + n, base[hive]); copy(tmp + n + slen(base[hive]), ".$$$");
    copy(dat, dir); copy(dat + n, base[hive]); copy(dat + n + slen(base[hive]), ".DAT");
    copy(old, dir); copy(old + n, base[hive]); copy(old + n + slen(base[hive]), ".DA0");
    DWORD len = 0;
    LONG r = K(W98RW_REG_HIVE_IMAGE, hive, 0, &len);
    if (r)
        return r;
    void *buf = HeapAlloc(GetProcessHeap(), 0, len);
    if (!buf)
        return ERROR_OUTOFMEMORY;
    r = K(W98RW_REG_HIVE_IMAGE, hive, buf, &len);
    if (!r && !write_file(tmp, buf, len)) {
        /* the disk may be too full for the new copy beside the backup:
           the backup (.DA0) goes first, then once more */
        DeleteFileA(tmp);
        plain(old);
        DeleteFileA(old);
        if (!write_file(tmp, buf, len))
            r = ERROR_REGISTRY_IO_FAILED;
    }
    HeapFree(GetProcessHeap(), 0, buf);
    if (r) {
        DeleteFileA(tmp);
        return r;
    }
    plain(old);
    DeleteFileA(old);
    plain(dat);
    if (!MoveFileA(dat, old))
        DeleteFileA(dat);
    if (!MoveFileA(tmp, dat))
        return ERROR_REGISTRY_IO_FAILED;
    K(W98RW_REG_HIVE_SAVED, hive);
    return ERROR_SUCCESS;
}

static LONG save_changed(void)
{
    char dir[128];
    DWORD dirty = 0;
    LONG r = K(W98RW_REG_HIVE_INFO, dir, &dirty), r2 = ERROR_SUCCESS;
    if (r)
        return r;
    for (u32 h = 0; h < 2; h++)
        if (dirty & (1u << h)) {
            LONG e = save_hive(dir, h);
            if (e)
                r2 = e;
            else if (h == 0) {      /* SYSTEM.REG was imported into the hive */
                char p[160];
                unsigned n = slen(dir);
                if (n + 11 < sizeof p) {
                    copy(p, dir);
                    copy(p + n, "SYSTEM.REG");
                    DeleteFileA(p);
                }
            }
        }
    return r2;
}

/* Changes made through this DLL wait to be written: `changed` since
 * changed_at (GetTickCount). All of this is one copy for every process
 * (the DLL is in the shared arena). */
#define SAVE_DELAY 2000u            /* ms of quiet before the hives are written */
#define SAVE_LATEST 10000u          /* or since the first change, when a program keeps writing */
#define SAVE_RETRY 30000u           /* after a write that failed (a full or read-only disk) */
static int changed, saving, failed;
static DWORD changed_at, first_at, failed_at;   /* the last change, the first one not written */

static void save_now(void)
{
    if (saving)
        return;
    saving = 1;
    changed = 0;
    if (save_changed()) {
        if (!changed)
            first_at = changed_at = GetTickCount();
        changed = 1;
        failed = 1;
        failed_at = GetTickCount();
    } else {
        failed = 0;
    }
    saving = 0;
}

static int hooked;                  /* KERNEL32 calls idle_save */
static void WINAPI idle_save(void);

/* on: KERNEL32 calls idle_save from every wait for messages; off: no more.
 * Only while a change waits: each Sleep(0) of every program pays for it. */
static void idle_hook(int on)
{
    static void (WINAPI *add)(void (WINAPI *)(void)), (WINAPI *drop)(void (WINAPI *)(void));
    if (!add) {
        HMODULE k = GetModuleHandleA("KERNEL32");
        add = (void *)GetProcAddress(k, "W98RW_AddIdleHook");
        drop = (void *)GetProcAddress(k, "W98RW_RemoveIdleHook");
    }
    if (add && drop)
        (on ? add : drop)(idle_save);
    hooked = on;
}

static void WINAPI idle_save(void)
{
    if (!changed) {
        idle_hook(0);
        return;
    }
    DWORD now = GetTickCount();
    if ((now - changed_at >= SAVE_DELAY || now - first_at >= SAVE_LATEST) &&
        (!failed || now - failed_at >= SAVE_RETRY))
        save_now();
}

/* KERNEL32 calls this in every shared DLL when a process ends */
EXPORT void WINAPI W98RW_ProcessEnd(DWORD pid)
{
    (void)pid;
    if (changed)
        save_now();
}

/* r: the result of a call that changes the registry */
static LONG wrote(LONG r)
{
    if (r != ERROR_SUCCESS)
        return r;
    changed_at = GetTickCount();
    if (!changed)
        first_at = changed_at;
    changed = 1;
    if (!hooked)
        idle_hook(1);
    return r;
}

/* The CREG image of a hive (0 HKEY_LOCAL_MACHINE, 1 HKEY_USERS) as the
 * kernel has it now; buf NULL: *len gets the size. For the win98rw tools
 * that edit the registry as a whole (common/regstore.c). */
EXPORT LONG WINAPI W98RW_GetHive(DWORD hive, BYTE *buf, DWORD *len)
{
    if (!len || hive > 1)
        return ERROR_INVALID_PARAMETER;
    return K(W98RW_REG_HIVE_IMAGE, hive, buf, len);
}

/* ---------------------------------------------------------- registry */

EXPORT LONG WINAPI RegOpenKeyA(HKEY k, LPCSTR sub, PHKEY out)
{
    if (!out)
        return ERROR_INVALID_PARAMETER;
    *out = NULL;
    return K(VMM_REG_OPEN_KEY, k, sub, out);
}

EXPORT LONG WINAPI RegOpenKeyExA(HKEY k, LPCSTR sub, DWORD opt, REGSAM sam, PHKEY out)
{
    (void)opt; (void)sam;
    return RegOpenKeyA(k, sub, out);
}

EXPORT LONG WINAPI RegCreateKeyA(HKEY k, LPCSTR sub, PHKEY out)
{
    if (!out)
        return ERROR_INVALID_PARAMETER;
    *out = NULL;
    return wrote(K(VMM_REG_CREATE_KEY, k, sub, out));
}

EXPORT LONG WINAPI RegCreateKeyExA(HKEY k, LPCSTR sub, DWORD res, LPSTR cls, DWORD opt, REGSAM sam,
                                    LPSECURITY_ATTRIBUTES sa, PHKEY out, LPDWORD disp)
{
    (void)res; (void)cls; (void)opt; (void)sam; (void)sa;
    if (!out)
        return ERROR_INVALID_PARAMETER;
    LONG r = RegOpenKeyA(k, sub, out);
    if (r == ERROR_SUCCESS) {
        if (disp)
            *disp = REG_OPENED_EXISTING_KEY;
        return r;
    }
    if (r != ERROR_FILE_NOT_FOUND)
        return r;
    r = RegCreateKeyA(k, sub, out);
    if (r == ERROR_SUCCESS && disp)
        *disp = REG_CREATED_NEW_KEY;
    return r;
}

EXPORT LONG WINAPI RegCloseKey(HKEY k) { return K(VMM_REG_CLOSE_KEY, k); }

EXPORT LONG WINAPI RegDeleteKeyA(HKEY k, LPCSTR sub)
{
    if (!sub || !*sub)
        return ERROR_BADKEY;        /* the key itself: not on 9x */
    return wrote(K(VMM_REG_DELETE_KEY, k, sub));
}

EXPORT LONG WINAPI RegDeleteValueA(HKEY k, LPCSTR name) { return wrote(K(VMM_REG_DELETE_VALUE, k, name ? name : "")); }

EXPORT LONG WINAPI RegEnumKeyA(HKEY k, DWORD i, LPSTR name, DWORD cch)
{
    if (!name)
        return ERROR_INVALID_PARAMETER;
    return K(VMM_REG_ENUM_KEY, k, i, name, cch);
}

EXPORT LONG WINAPI RegEnumKeyExA(HKEY k, DWORD i, LPSTR name, LPDWORD cch, LPDWORD res, LPSTR cls,
                                  LPDWORD ccls, PFILETIME ft)
{
    (void)res;
    if (!name || !cch)
        return ERROR_INVALID_PARAMETER;
    LONG r = K(VMM_REG_ENUM_KEY, k, i, name, *cch);
    if (r == ERROR_SUCCESS)
        *cch = slen(name);
    if (cls && ccls && *ccls)
        cls[0] = 0;
    if (ccls)
        *ccls = 0;
    if (ft)
        ft->dwLowDateTime = ft->dwHighDateTime = 0;
    return r;
}

EXPORT LONG WINAPI RegEnumValueA(HKEY k, DWORD i, LPSTR name, LPDWORD cch, LPDWORD res, LPDWORD type,
                                  LPBYTE data, LPDWORD cb)
{
    (void)res;
    if (!name || !cch || (data && !cb))
        return ERROR_INVALID_PARAMETER;
    return K(VMM_REG_ENUM_VALUE, k, i, name, cch, 0, type, data, cb);
}

EXPORT LONG WINAPI RegQueryValueA(HKEY k, LPCSTR sub, LPSTR data, PLONG cb)
{
    return K(VMM_REG_QUERY_VALUE, k, sub, data, cb);
}

EXPORT LONG WINAPI RegQueryValueExA(HKEY k, LPCSTR name, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD cb)
{
    (void)res;
    if (data && !cb)
        return ERROR_INVALID_PARAMETER;
    return K(VMM_REG_QUERY_VALUE_EX, k, name ? name : "", 0, type, data, cb);
}

EXPORT LONG WINAPI RegSetValueA(HKEY k, LPCSTR sub, DWORD type, LPCSTR data, DWORD cb)
{
    if (type != REG_SZ || !data)
        return ERROR_INVALID_PARAMETER;
    return wrote(K(VMM_REG_SET_VALUE, k, sub, type, data, cb));
}

EXPORT LONG WINAPI RegSetValueExA(HKEY k, LPCSTR name, DWORD res, DWORD type, const BYTE *data, DWORD cb)
{
    (void)res;
    if (cb && !data)
        return ERROR_INVALID_PARAMETER;
    return wrote(K(VMM_REG_SET_VALUE_EX, k, name ? name : "", 0, type, data, cb));
}

EXPORT LONG WINAPI RegQueryInfoKeyA(HKEY k, LPSTR cls, LPDWORD ccls, LPDWORD res, LPDWORD subkeys,
                                     LPDWORD maxsub, LPDWORD maxcls, LPDWORD values, LPDWORD maxvname,
                                     LPDWORD maxvdata, LPDWORD secdesc, PFILETIME ft)
{
    (void)res;
    return K(VMM_REG_QUERY_INFO_KEY, k, cls, ccls, 0, subkeys, maxsub, maxcls, values, maxvname, maxvdata, secdesc, ft);
}

EXPORT LONG WINAPI RegFlushKey(HKEY k)
{
    LONG r = K(VMM_REG_FLUSH_KEY, k);
    if (r)
        return r;
    changed = 0;
    r = save_changed();
    if (r)
        changed = 1, first_at = changed_at = GetTickCount();
    else
        failed = 0;
    return r;
}

EXPORT LONG WINAPI RegNotifyChangeKeyValue(HKEY k, BOOL sub, DWORD filter, HANDLE ev, BOOL async)
{
    (void)k; (void)sub; (void)filter; (void)ev; (void)async;
    return ERROR_CALL_NOT_IMPLEMENTED;
}

EXPORT LONG WINAPI RegConnectRegistryA(LPCSTR machine, HKEY k, PHKEY out)
{
    if (machine && *machine)
        return ERROR_BAD_NETPATH;
    return RegOpenKeyA(k, NULL, out);
}

/* Unicode registry: not on Windows 98 */
#define NOT_ON_9X(name, ...) EXPORT LONG WINAPI name(__VA_ARGS__) { return ERROR_CALL_NOT_IMPLEMENTED; }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
NOT_ON_9X(RegOpenKeyW, HKEY k, LPCWSTR s, PHKEY o)
NOT_ON_9X(RegOpenKeyExW, HKEY k, LPCWSTR s, DWORD a, REGSAM b, PHKEY o)
NOT_ON_9X(RegCreateKeyW, HKEY k, LPCWSTR s, PHKEY o)
NOT_ON_9X(RegCreateKeyExW, HKEY k, LPCWSTR s, DWORD a, LPWSTR c, DWORD d, REGSAM e, LPSECURITY_ATTRIBUTES f, PHKEY o, LPDWORD g)
NOT_ON_9X(RegDeleteKeyW, HKEY k, LPCWSTR s)
NOT_ON_9X(RegDeleteValueW, HKEY k, LPCWSTR s)
NOT_ON_9X(RegEnumKeyW, HKEY k, DWORD i, LPWSTR n, DWORD c)
NOT_ON_9X(RegEnumKeyExW, HKEY k, DWORD i, LPWSTR n, LPDWORD c, LPDWORD r, LPWSTR l, LPDWORD m, PFILETIME f)
NOT_ON_9X(RegEnumValueW, HKEY k, DWORD i, LPWSTR n, LPDWORD c, LPDWORD r, LPDWORD t, LPBYTE d, LPDWORD b)
NOT_ON_9X(RegQueryValueW, HKEY k, LPCWSTR s, LPWSTR d, PLONG c)
NOT_ON_9X(RegQueryValueExW, HKEY k, LPCWSTR n, LPDWORD r, LPDWORD t, LPBYTE d, LPDWORD c)
NOT_ON_9X(RegSetValueW, HKEY k, LPCWSTR s, DWORD t, LPCWSTR d, DWORD c)
NOT_ON_9X(RegSetValueExW, HKEY k, LPCWSTR n, DWORD r, DWORD t, const BYTE *d, DWORD c)
NOT_ON_9X(RegQueryInfoKeyW, HKEY k, LPWSTR c, LPDWORD a, LPDWORD r, LPDWORD b, LPDWORD d, LPDWORD e, LPDWORD f, LPDWORD g, LPDWORD h, LPDWORD i, PFILETIME j)
#pragma GCC diagnostic pop

/* ------------------------------------------------------------- other */

EXPORT BOOL WINAPI GetUserNameA(LPSTR buf, LPDWORD n)
{
    char name[64] = "User";
    DWORD len = sizeof name, type;
    HKEY k;
    if (RegOpenKeyA(HKEY_LOCAL_MACHINE, "Network\\Logon", &k) == ERROR_SUCCESS) {
        if (RegQueryValueExA(k, "username", NULL, &type, (BYTE *)name, &len) != ERROR_SUCCESS ||
            type != REG_SZ || !name[0])
            copy(name, "User");
        RegCloseKey(k);
    }
    name[sizeof name - 1] = 0;
    DWORD need = slen(name) + 1;
    if (!buf || !n || *n < need) {
        if (n)
            *n = need;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    copy(buf, name);
    *n = need;
    return TRUE;
}

/* Security descriptors are plain data: building one works on Windows 98
 * too, and the objects it is then given to ignore it. InstallShield 5
 * builds one for its uninstaller log and gives up if it cannot. */
EXPORT BOOL WINAPI InitializeSecurityDescriptor(PSECURITY_DESCRIPTOR d, DWORD rev)
{
    if (!d || rev != SECURITY_DESCRIPTOR_REVISION) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    SECURITY_DESCRIPTOR z = { .Revision = SECURITY_DESCRIPTOR_REVISION };
    *(SECURITY_DESCRIPTOR *)d = z;
    return TRUE;
}

EXPORT BOOL WINAPI IsValidSecurityDescriptor(PSECURITY_DESCRIPTOR d)
{
    return d && ((SECURITY_DESCRIPTOR *)d)->Revision == SECURITY_DESCRIPTOR_REVISION;
}

static SECURITY_DESCRIPTOR *sd_abs(PSECURITY_DESCRIPTOR d)
{
    SECURITY_DESCRIPTOR *s = d;
    if (!IsValidSecurityDescriptor(d)) {
        SetLastError(ERROR_INVALID_SECURITY_DESCR);
        return NULL;
    }
    if (s->Control & SE_SELF_RELATIVE) {
        SetLastError(ERROR_INVALID_SECURITY_DESCR);
        return NULL;
    }
    return s;
}

EXPORT BOOL WINAPI SetSecurityDescriptorDacl(PSECURITY_DESCRIPTOR d, BOOL present, PACL acl, BOOL def)
{
    SECURITY_DESCRIPTOR *s = sd_abs(d);
    if (!s)
        return FALSE;
    s->Control &= ~(SE_DACL_PRESENT | SE_DACL_DEFAULTED);
    s->Dacl = present ? acl : NULL;
    if (present)
        s->Control |= SE_DACL_PRESENT | (def ? SE_DACL_DEFAULTED : 0);
    return TRUE;
}

EXPORT BOOL WINAPI SetSecurityDescriptorOwner(PSECURITY_DESCRIPTOR d, PSID o, BOOL def)
{
    SECURITY_DESCRIPTOR *s = sd_abs(d);
    if (!s)
        return FALSE;
    s->Owner = o;
    s->Control = (s->Control & ~SE_OWNER_DEFAULTED) | (def ? SE_OWNER_DEFAULTED : 0);
    return TRUE;
}

EXPORT BOOL WINAPI SetSecurityDescriptorGroup(PSECURITY_DESCRIPTOR d, PSID g, BOOL def)
{
    SECURITY_DESCRIPTOR *s = sd_abs(d);
    if (!s)
        return FALSE;
    s->Group = g;
    s->Control = (s->Control & ~SE_GROUP_DEFAULTED) | (def ? SE_GROUP_DEFAULTED : 0);
    return TRUE;
}

/* NT security: not on Windows 98 */
#define NT_ONLY(name, ...) EXPORT BOOL WINAPI name(__VA_ARGS__) { SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return FALSE; }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
NT_ONLY(OpenProcessToken, HANDLE p, DWORD a, PHANDLE t)
NT_ONLY(OpenThreadToken, HANDLE p, DWORD a, BOOL s, PHANDLE t)
NT_ONLY(LookupPrivilegeValueA, LPCSTR s, LPCSTR n, PLUID l)
NT_ONLY(AdjustTokenPrivileges, HANDLE t, BOOL d, PTOKEN_PRIVILEGES n, DWORD l, PTOKEN_PRIVILEGES p, PDWORD r)
NT_ONLY(GetTokenInformation, HANDLE t, TOKEN_INFORMATION_CLASS c, LPVOID i, DWORD l, PDWORD r)
NT_ONLY(AllocateAndInitializeSid, PSID_IDENTIFIER_AUTHORITY a, BYTE n, DWORD s0, DWORD s1, DWORD s2, DWORD s3, DWORD s4, DWORD s5, DWORD s6, DWORD s7, PSID *s)
NT_ONLY(CheckTokenMembership, HANDLE t, PSID s, PBOOL m)
NT_ONLY(EqualSid, PSID a, PSID b)
NT_ONLY(CopySid, DWORD n, PSID d, PSID s)
NT_ONLY(SetThreadToken, PHANDLE th, HANDLE t)
NT_ONLY(SetTokenInformation, HANDLE t, TOKEN_INFORMATION_CLASS c, LPVOID i, DWORD l)
NT_ONLY(DuplicateToken, HANDLE t, SECURITY_IMPERSONATION_LEVEL l, PHANDLE n)
NT_ONLY(RevertToSelf, void)
NT_ONLY(PrivilegeCheck, HANDLE t, PPRIVILEGE_SET p, LPBOOL r)
NT_ONLY(MakeSelfRelativeSD, PSECURITY_DESCRIPTOR a, PSECURITY_DESCRIPTOR r, LPDWORD n)
NT_ONLY(MakeAbsoluteSD, PSECURITY_DESCRIPTOR r, PSECURITY_DESCRIPTOR a, LPDWORD an, PACL d, LPDWORD dn,
        PACL s, LPDWORD sn, PSID o, LPDWORD on, PSID g, LPDWORD gn)
NT_ONLY(GetSecurityDescriptorOwner, PSECURITY_DESCRIPTOR d, PSID *o, LPBOOL f)
NT_ONLY(GetSecurityDescriptorGroup, PSECURITY_DESCRIPTOR d, PSID *g, LPBOOL f)
NT_ONLY(GetSecurityDescriptorControl, PSECURITY_DESCRIPTOR d, PSECURITY_DESCRIPTOR_CONTROL c, LPDWORD r)
NT_ONLY(InitializeAcl, PACL a, DWORD n, DWORD r)
NT_ONLY(GetAce, PACL a, DWORD i, LPVOID *ace)
NT_ONLY(AddAccessAllowedAce, PACL a, DWORD r, DWORD m, PSID s)
NT_ONLY(AddAccessDeniedAce, PACL a, DWORD r, DWORD m, PSID s)
NT_ONLY(GetFileSecurityA, LPCSTR f, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d, DWORD n, LPDWORD r)
NT_ONLY(SetFileSecurityA, LPCSTR f, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d)
NT_ONLY(SetFileSecurityW, LPCWSTR f, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d)
NT_ONLY(LookupAccountNameA, LPCSTR s, LPCSTR n, PSID sid, LPDWORD sn, LPSTR d, LPDWORD dn, PSID_NAME_USE u)
NT_ONLY(LookupAccountSidW, LPCWSTR s, PSID sid, LPWSTR n, LPDWORD nn, LPWSTR d, LPDWORD dn, PSID_NAME_USE u)
#pragma GCC diagnostic pop

EXPORT PVOID WINAPI FreeSid(PSID s) { (void)s; return NULL; }
EXPORT DWORD WINAPI GetLengthSid(PSID s) { (void)s; SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return 0; }
EXPORT DWORD WINAPI GetSidLengthRequired(UCHAR n) { (void)n; SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return 0; }
EXPORT PUCHAR WINAPI GetSidSubAuthorityCount(PSID s) { (void)s; SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return NULL; }
EXPORT DWORD WINAPI GetSecurityDescriptorLength(PSECURITY_DESCRIPTOR d) { (void)d; return 0; }
EXPORT SERVICE_STATUS_HANDLE WINAPI RegisterServiceCtrlHandlerA(LPCSTR n, LPHANDLER_FUNCTION f)
{
    (void)n; (void)f;
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return 0;
}
EXPORT LONG WINAPI RegGetKeySecurity(HKEY k, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d, LPDWORD n)
{
    (void)k; (void)i; (void)d; (void)n;
    return ERROR_CALL_NOT_IMPLEMENTED;
}
EXPORT LONG WINAPI RegSetKeySecurity(HKEY k, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d)
{
    (void)k; (void)i; (void)d;
    return ERROR_CALL_NOT_IMPLEMENTED;
}

/* event log: there is none; reports succeed and go nowhere */
EXPORT HANDLE WINAPI RegisterEventSourceA(LPCSTR server, LPCSTR source) { (void)server; (void)source; return (HANDLE)1; }
EXPORT BOOL WINAPI DeregisterEventSource(HANDLE h) { (void)h; return TRUE; }
EXPORT BOOL WINAPI ReportEventA(HANDLE h, WORD type, WORD cat, DWORD id, PSID sid, WORD n, DWORD size,
                                 LPCSTR *strings, LPVOID data)
{
    (void)h; (void)type; (void)cat; (void)id; (void)sid; (void)n; (void)size; (void)strings; (void)data;
    return TRUE;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID res)
{
    (void)h; (void)res;
    if (why == DLL_PROCESS_DETACH && vendor_have()) {
        save_changed();
        K(W98RW_REG_CLOSE_ALL, 0);
    }
    return TRUE;
}

/* the service control manager: Windows 98 has none, these calls fail
 * with ERROR_CALL_NOT_IMPLEMENTED as they do there */
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define SC_STUB(ret, name, args) \
    EXPORT ret WINAPI name args { SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return 0; }
SC_STUB(SC_HANDLE, OpenSCManagerA, (LPCSTR m, LPCSTR db, DWORD acc))
SC_STUB(SC_HANDLE, OpenServiceA, (SC_HANDLE m, LPCSTR name, DWORD acc))
SC_STUB(SC_HANDLE, CreateServiceA, (SC_HANDLE m, LPCSTR name, LPCSTR disp, DWORD acc, DWORD type, DWORD start,
                                    DWORD err, LPCSTR path, LPCSTR grp, LPDWORD tag, LPCSTR deps, LPCSTR user,
                                    LPCSTR pw))
SC_STUB(BOOL, StartServiceA, (SC_HANDLE s, DWORD n, LPCSTR *args))
SC_STUB(BOOL, ControlService, (SC_HANDLE s, DWORD c, LPSERVICE_STATUS st))
SC_STUB(BOOL, DeleteService, (SC_HANDLE s))
SC_STUB(BOOL, CloseServiceHandle, (SC_HANDLE s))
SC_STUB(BOOL, QueryServiceStatus, (SC_HANDLE h, LPSERVICE_STATUS s))
SC_STUB(BOOL, QueryServiceConfigA, (SC_HANDLE h, LPQUERY_SERVICE_CONFIGA c, DWORD n, LPDWORD r))
SC_STUB(BOOL, ChangeServiceConfigA, (SC_HANDLE h, DWORD t, DWORD st, DWORD e, LPCSTR p, LPCSTR g, LPDWORD tag,
        LPCSTR dep, LPCSTR u, LPCSTR pw, LPCSTR d))
SC_STUB(BOOL, EnumDependentServicesA, (SC_HANDLE h, DWORD st, LPENUM_SERVICE_STATUSA s, DWORD n, LPDWORD r, LPDWORD c))
SC_STUB(BOOL, GetServiceDisplayNameA, (SC_HANDLE h, LPCSTR k, LPSTR d, LPDWORD n))
SC_STUB(BOOL, SetServiceStatus, (SERVICE_STATUS_HANDLE h, LPSERVICE_STATUS s))
SC_STUB(BOOL, StartServiceCtrlDispatcherA, (const SERVICE_TABLE_ENTRYA *t))
