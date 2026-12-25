/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H03: how long first loads of DLLs and a program start hold the others up.
 * A peer process counts and a high-priority thread sleeps 10 ms at a time,
 * as in WAITPROB. Run through scripts/loadgap.sh on a disposable disk.
 *
 * LOADGAP reads: the same for what the system reads and writes for itself
 * in a call, each of files nobody has used since the boot.
 *
 * LOADGAP starts: a program found along PATH, the first text in fonts nobody
 * has used, and first loads from the CD in D:, if there is one.
 *
 * -DLG_DLL: a DLL with 128 KiB of pointers, so loading it anywhere but at
 * its base touches every page. -DLG_EXE: a program that imports one. */
#include <windows.h>

#ifdef LG_DLL
static int one;
#define P4 &one, &one, &one, &one
#define P64 P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4
#define P1K P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64
static int *table[32768] = {
    P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K,
    P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K,
};

/* how many of the pointers are right: 32768 */
__declspec(dllexport) int lg_check(void)
{
    int n = 0;
    for (int i = 0; i < 32768; i++)
        n += *(int *volatile *)&table[i] == &one;
    return n;
}

BOOL WINAPI entry(HINSTANCE module, DWORD why, LPVOID reserved)
{
    (void)module; (void)reserved;
    if (why == DLL_PROCESS_ATTACH)
        one = GetTickCount() != 0;
    return TRUE;
}
#elif defined(LG_EXE)
__declspec(dllimport) int lg_check(void);
void WINAPI start(void) { ExitProcess(lg_check() == 32768 ? 77 : 1); }
#else
#define GAP "LOADGAP"
#include "gap.h"

static HMODULE load(const char *label, const char *name)
{
    DWORD t = begin();
    HMODULE h = LoadLibraryA(name);
    end(label, t);
    check(h != NULL, name);
    return h;
}

static void right(HMODULE h)
{
    int (*f)(void) = (int (*)(void))GetProcAddress(h, "lg_check");
    check(f && f() == 32768, "lg_check");
}

static void run(const char *label, const char *path, DWORD want)
{
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    DWORD code = 0, t = begin();
    BOOL ok = CreateProcessA(path, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    if (ok) {
        if (want)
            WaitForSingleObject(pi.hProcess, 20000);
        else
            WaitForInputIdle(pi.hProcess, 20000);
    }
    end(label, t);
    check(ok, path);
    if (!want) {                /* its window goes, and what was under it is drawn */
        char closed[32];
        wsprintfA(closed, "%s-end", label);
        t = begin();
        TerminateProcess(pi.hProcess, 0);
        WaitForSingleObject(pi.hProcess, 5000);
        Sleep(100);
        end(closed, t);
    }
    WaitForSingleObject(pi.hProcess, 5000);
    GetExitCodeProcess(pi.hProcess, &code);
    check(code == want, "exit code");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

static DWORD WINAPI loader(void *name)
{
    /* not a tail call: a call that returns into KERNEL32 does not wait */
    volatile DWORD h = (DWORD)LoadLibraryA(name);
    return h;
}

/* A thread and a program ended while the disk is read for their load:
 * nothing may stay open or loaded, and the next load works. The disk is
 * slow enough that ms after the start neither has got further. */
static void ended(DWORD ms)
{
    static const char dll[] = "C:\\LGKILL.DLL", exe[] = "C:\\LGKILL.EXE";
    HANDLE t = CreateThread(NULL, 0, loader, (void *)dll, 0, NULL);
    Sleep(ms);
    DWORD code = 0;
    check(t && GetExitCodeThread(t, &code) && code == STILL_ACTIVE, "thread done too early");
    check(!GetModuleHandleA(dll), "loaded already");
    check(TerminateThread(t, 55) && WaitForSingleObject(t, 5000) == WAIT_OBJECT_0, "end thread");
    CloseHandle(t);
    /* two at once: one module, a reference each */
    t = CreateThread(NULL, 0, loader, (void *)dll, 0, NULL);
    HMODULE h = LoadLibraryA(dll);
    check(h && t && WaitForSingleObject(t, 5000) == WAIT_OBJECT_0 && GetExitCodeThread(t, &code) &&
          code == (DWORD)h, "two loads after the end");
    CloseHandle(t);
    check(FreeLibrary(h) && GetModuleHandleA(dll) == h, "one reference left");
    right(h);
    check(FreeLibrary(h) && !GetModuleHandleA(dll), "free after the end");
    check(DeleteFileA(dll), "a handle of the DLL is left");
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    check(CreateProcessA(exe, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), exe);
    Sleep(ms);
    check(TerminateProcess(pi.hProcess, 56) && WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0, "end program");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    Sleep(50);
    check(DeleteFileA(exe), "a handle of the program is left");
    debug_out("LOADGAP ended ok\r\n");
}

#define TIMED(label, ok, call) do { \
    DWORD at_ = begin(); \
    DWORD r_ = (DWORD)(call); \
    end(label, at_); \
    check(r_ ok, label); \
} while (0)

static FARPROC from(const char *dll, const char *name)
{
    HMODULE h = LoadLibraryA(dll);
    FARPROC f = h ? GetProcAddress(h, name) : NULL;
    check(f != NULL, name);
    return f;
}

/* n bytes into a new file, step at a time */
static BOOL fill(const char *name, DWORD n, DWORD step)
{
    HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    char *b = VirtualAlloc(NULL, step, MEM_COMMIT, PAGE_READWRITE);
    BOOL ok = h != INVALID_HANDLE_VALUE && b;
    DWORD got = 0;
    for (DWORD i = 0; ok && b && i < step; i += 4096)
        b[i] = (char)i;
    for (DWORD at = 0; ok && at < n; at += step)
        ok = WriteFile(h, b, step, &got, NULL) && got == step;
    CloseHandle(h);
    VirtualFree(b, 0, MEM_RELEASE);
    return ok;
}

static BOOL small_files(void)
{
    char name[32];
    BOOL ok = CreateDirectoryA("C:\\LGREADS\\NEW", NULL);
    for (int i = 0; ok && i < 20; i++) {
        wsprintfA(name, "C:\\LGREADS\\NEW\\F%d.TXT", i);
        ok = fill(name, 4096, 4096);
    }
    return ok;
}

static BOOL small_delete(void)
{
    char name[32];
    BOOL ok = TRUE;
    for (int i = 0; ok && i < 20; i++) {
        wsprintfA(name, "C:\\LGREADS\\NEW\\F%d.TXT", i);
        ok = DeleteFileA(name);
    }
    return ok && RemoveDirectoryA("C:\\LGREADS\\NEW");
}

static void reads(void)
{
    static const GUID ddraw = { 0xD7B70EE0, 0x4340, 0x11CF, { 0xB0, 0x63, 0, 0x20, 0xAF, 0xC2, 0xCD, 0x35 } };
    static const GUID unknown = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    typedef HRESULT (WINAPI *init_t)(void *);
    typedef HRESULT (WINAPI *create_t)(const GUID *, void *, DWORD, const GUID *, void **);
    typedef DWORD (WINAPI *size_t_)(const char *, DWORD *);
    typedef HICON (WINAPI *icon_t)(HINSTANCE, const char *, UINT);
    typedef BOOL (WINAPI *play_t)(const char *, HMODULE, DWORD);
    init_t init = (init_t)from("OLE32.DLL", "CoInitialize");
    create_t create = (create_t)from("OLE32.DLL", "CoCreateInstance");
    size_t_ ver = (size_t_)from("VERSION.DLL", "GetFileVersionInfoSizeA");
    icon_t icon = (icon_t)from("SHELL32.DLL", "ExtractIconA");
    play_t play = (play_t)from("WINMM.DLL", "PlaySoundA");
    char out[64];
    DWORD z = 0;
    void *obj = NULL;
    init(NULL);
    Sleep(1500);
    TIMED("ini", == 5, GetPrivateProfileStringA("last", "key", "", out, sizeof out, "C:\\LGREADS\\ONE.INI"));
    TIMED("ini-write", != 0, WritePrivateProfileStringA("last", "key", "other", "C:\\LGREADS\\TWO.INI"));
    TIMED("bitmap", != 0, LoadImageA(NULL, "C:\\LGREADS\\PICTURE.BMP", IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE));
    TIMED("icon", > 1, icon(NULL, "C:\\LGREADS\\ICON.EXE", 0));
    TIMED("version", != 1, ver("C:\\LGREADS\\VER.EXE", &z));
    TIMED("com", != 1, create(&ddraw, NULL, 1, &unknown, &obj));
    TIMED("wave", != 2, play("C:\\LGREADS\\SOUND.WAV", NULL, 0x20003));
    play(NULL, NULL, 0);
    TIMED("wave2", != 2, play("C:\\LGREADS\\SOUND2.WAV", NULL, 0x20003));
    play(NULL, NULL, 0);                /* the clock may step when the PC speaker's samples end */
    Sleep(200);
    TIMED("copy", != 0, CopyFileA("C:\\LGREADS\\BIG.BIN", "C:\\LGREADS\\COPY.BIN", FALSE));
    TIMED("create", != 0, small_files());
    TIMED("delete", != 0, small_delete());
    TIMED("write-64k", != 0, fill("C:\\LGREADS\\W1.BIN", 6 << 20, 65536));
    Sleep(4000);
    TIMED("write-1m", != 0, fill("C:\\LGREADS\\W2.BIN", 6 << 20, 1 << 20));
    Sleep(4000);
    TIMED("write-over", != 0, fill("C:\\LGREADS\\W1.BIN", 6 << 20, 65536));
    TIMED("delete-big", != 0, DeleteFileA("C:\\LGREADS\\W2.BIN"));
}

/* a line of text in a font that no program has used since the boot */
static BOOL first_text(HDC dc, const char *face, int weight)
{
    static const char text[] = "The first text \x8f\x90\x91 0123456789";
    HFONT f = CreateFontA(-16, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, face);
    HGDIOBJ was = SelectObject(dc, f);
    BOOL ok = TextOutA(dc, 0, 0, text, sizeof text - 1);
    SelectObject(dc, was);
    DeleteObject(f);
    return ok;
}

static void starts(void)
{
    char cmd[] = "LGPATH.EXE";
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    DWORD code = 0;
    /* CreateProcess alone: the start itself is timed by run() */
    TIMED("path", != 0, CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    WaitForSingleObject(pi.hProcess, 20000);
    check(GetExitCodeProcess(pi.hProcess, &code) && code == 77, "LGPATH.EXE");
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateBitmap(400, 40, 1, 1, NULL);
    check(dc && bm && SelectObject(dc, bm), "bitmap");
    TIMED("text", != 0, TextOutA(dc, 0, 0, "The desktop's own font", 22));
    TIMED("font", != 0, first_text(dc, "Courier New", FW_BOLD));
    TIMED("font2", != 0, first_text(dc, "Times New Roman", FW_NORMAL));
    TIMED("font2-again", != 0, first_text(dc, "Times New Roman", FW_NORMAL));
    if (GetFileAttributesA("D:\\LGCD.ID") == 0xFFFFFFFFu)
        return;
    Sleep(1000);
    HMODULE h = load("cd-dll", "D:\\DLLS\\LGONE.DLL");
    right(h);
    HMODULE m = load("cd-moved", "D:\\DLLS\\LGTWO.DLL");
    right(m);
    check(FreeLibrary(m) && FreeLibrary(h), "free");
    run("cd-start", "D:\\PROGRAM\\LGEXE.EXE", 77);
    run("cd-start2", "D:\\PROGRAM\\LGEXE.EXE", 77);
}

void WINAPI start(void)
{
    gap_init();
    debug_out("LOADGAP start\r\n");
    gap_start();
    Sleep(2000);                /* the desktop has settled */
    DWORD t = begin();
    Sleep(250);
    end("idle", t);
    const char *cl = GetCommandLineA();
    int last = cl[lstrlenA(cl) - 1] == 's' ? cl[lstrlenA(cl) - 2] : 0;
    if (!last) {                /* WIN.INI's run= gives no arguments */
        char arg[16] = "";
        HANDLE h = CreateFileA("C:\\LOADGAP.ARG", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        DWORD got = 0;
        if (h != INVALID_HANDLE_VALUE && ReadFile(h, arg, sizeof arg - 1, &got, NULL) && got > 1)
            last = arg[got - 2];
        CloseHandle(h);
    }
    if (last) {                 /* LOADGAP reads, LOADGAP starts */
        (last == 'd' ? reads : starts)();
        gap_stop();
        debug_out("LOADGAP done\r\n");
        ExitProcess(0);
    }
    HMODULE a = load("own", "C:\\LGONE.DLL"), b = load("moved", "C:\\LGTWO.DLL");
    check(a != b, "one place for two");
    right(a);
    right(b);
    check(FreeLibrary(b), "free");
    load("system", "DSOUND.DLL");
    load("tree", "COMDLG32.DLL");
    run("start", "C:\\LGEXE.EXE", 77);
    run("start2", "C:\\LGEXE.EXE", 77);     /* the same, all of it in the cache */
    run("fm", "C:\\BENCH\\FM.EXE", 0);
    run("fm2", "C:\\BENCH\\FM.EXE", 0);
    check(FreeLibrary(load("third", "C:\\LGTHREE.DLL")), "free");
    t = begin();
    for (int i = 0; i < 100; i++) {
        HMODULE h = LoadLibraryA("C:\\LGTHREE.DLL");
        check(h && FreeLibrary(h), "warm");
    }
    end("warm", t);
    check(FreeLibrary(a), "free");
    ended(5);
    gap_stop();
    debug_out("LOADGAP done\r\n");
    ExitProcess(0);
}
#endif
