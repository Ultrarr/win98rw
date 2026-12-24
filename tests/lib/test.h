/* Output and checks of a Win32 test program without a C library. The
 * program says before it includes this:
 *   TEST          its name, a string: what each line begins with
 *   TEST_SCREEN   (optional) it takes the screen, so the console gets the
 *                 speeds, failures and the result when it ends
 *   TEST_FAILS    (optional) how many failures a run on Windows 98 goes on
 *                 past; here the first one ends the program
 *   TEST_CLEANUP  (optional) a statement to run before the program ends
 * The exit code is the number of the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TEST_H
#define TEST_H
#include "guest.h"
#ifndef TEST_FAILS
#define TEST_FAILS 0
#endif

static int __attribute__((unused)) check_no;
static int fails, first_fail;
static int on_w98rw = 1, test_mode;      /* our kernel under us; /T */
static HANDLE test_log = INVALID_HANDLE_VALUE;
#ifdef TEST_SCREEN
static char summary[2048];
static int summary_len;
#endif

/* For one that runs on Windows 98 too: there the lines go to TEST.LOG in
 * the current directory as well. */
static inline void test_start(void)
{
    on_w98rw = GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_Yield") != NULL;
    test_mode = has(GetCommandLineA(), 't');
    if (!on_w98rw)
        test_log = CreateFileA(TEST ".LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
}

static void out(const char *s)
{
    /* in one piece: a line of another program's GDI32 in the middle of a
     * result hides it from the scripts */
    HANDLE me = GetCurrentThread();
    int prio = GetThreadPriority(me);
    DWORD w, n = (DWORD)lstrlenA(s);
    SetThreadPriority(me, THREAD_PRIORITY_TIME_CRITICAL);
    debug_out(s);
    SetThreadPriority(me, prio);
    if (test_log != INVALID_HANDLE_VALUE)
        WriteFile(test_log, s, n, &w, NULL);
#ifndef TEST_SCREEN
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, NULL);
#endif
}

/* a line: "TEST: text" */
static void note(const char *fmt, ...)
{
    char b[400] = TEST ": ", *t = b + sizeof TEST + 1;
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(t, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
#ifdef TEST_SCREEN
    int n = lstrlenA(b);
    if ((*t == 's' || *t == 'F' || *t == 'P' || (*t == 'd' && t[1] == 'e' && t[2] == 'v')) &&
        summary_len + n < (int)sizeof summary) {
        memcpy(summary + summary_len, b, (size_t)n);
        summary_len += n;
    }
#endif
}

static void __attribute__((noreturn)) finish(int code)
{
#ifdef TEST_CLEANUP
    TEST_CLEANUP;
#endif
#ifdef TEST_SCREEN
    DWORD w;
    if (on_w98rw && summary_len)
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), summary, (DWORD)summary_len, &w, NULL);
#endif
    ExitProcess((UINT)code);
}

static void __attribute__((unused)) fail_at(int n, const char *file, int line, const char *fmt, ...)
{
    DWORD err = GetLastError();
    char b[300];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(b, fmt, ap);
    va_end(ap);
    note("FAIL %d (%s:%d, error %lu): %s", n, file, line, err, b);
    if (!first_fail)
        first_fail = n;
    if (on_w98rw || ++fails > TEST_FAILS)
        finish(n);
}
#define CHECK(cond, ...) \
    do { check_no++; if (!(cond)) fail_at(check_no, __FILE__, __LINE__, __VA_ARGS__); } while (0)
/* a call that returns an HRESULT */
#define HR(call, want) \
    do { \
        HRESULT hr_ = (call); \
        CHECK(hr_ == (want), "%s returned %x, want %x", #call, (unsigned)hr_, (unsigned)(want)); \
    } while (0)

#endif
