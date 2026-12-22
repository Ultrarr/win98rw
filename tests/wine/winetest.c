/* WINETEST.EXE - runs Wine's conformance tests (built by
 * scripts/winetest.sh) and compares their failure counts with the ones
 * recorded for win98rw. Each line of the list file (WINETEST.LST by
 * default) names a test program, a test in it, the most failures that test
 * may have and, optionally, a time limit in seconds:
 *     DSOUND_T.EXE dsound8 12 120
 * A test runs as a child process whose output goes to a file; the runner
 * copies it to port E9h (with /T: QEMU's debug console, also on Windows 98
 * where Win32 programs reach that port), then reads the summary line the
 * test prints at its end. A test passes when it ends by itself with no more
 * failures than the list allows, or ends no worse than the list records
 * (nostart, then timeout, then crash, then any count of failures). A test
 * recorded as "hang" (it stops the whole system, so the runner's own time
 * limit never comes) is not started; it passes as long as it stays so. WINETEST.TXT gets one line per test in
 * the list's format, with the failures counted (and port E9h the same
 * lines after "WINETEST-LST: "), so a run on another system (Windows 98,
 * scripts/winetest-ref.sh) gives its own list.
 *     WINETEST [/T] [/A] [/L] [list]
 * /A: all output, not the first lines; /L: the output also as it comes
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <io.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static int testmode, alllines, live;
static FILE *report;

static void out(const char *s)
{
    fputs(s, stdout);
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void outf(const char *fmt, ...)
{
    char b[600];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    out(b);
}

/* the summary run_test() in Wine's test.h prints:
 * "%04x:%s:%s %d tests executed (%d marked as todo, %d as flaky, %d failures), %d skipped." */
static int summary(const char *line, const char *test, int *run, int *fails, int *skips)
{
    const char *p = strchr(line, ':');
    size_t n = strlen(test);
    if (!p || strncmp(p + 1, test, n) || p[1 + n] != ':')
        return 0;
    p = strchr(p + 2 + n, ' ');
    int todo, flaky;
    if (!p || sscanf(p, " %d tests executed (%d marked as todo, %d as flaky, %d failure", run, &todo, &flaky, fails) != 4)
        return 0;
    p = strstr(p, "), ");           /* "1 failure), " or "2 failures), " */
    return p && sscanf(p + 3, "%d skipped", skips) == 1;
}

/* Ends what a test left running: the processes it started (a client or
 * server of a cross-process test) and theirs, once the test itself has
 * ended, by itself or by its time limit. Left running, such a process
 * keeps its windows and its conversations, and a later test that
 * broadcasts or waits for input waits for it until its own time limit
 * (user32 dde's clients, then input). Returns how many it ended. */
static int end_left(DWORD pid)
{
    DWORD tree[64];
    int n = 1, ended = 0, grew = 1;
    tree[0] = pid;
    while (grew) {
        grew = 0;
        HANDLE sh = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (sh == INVALID_HANDLE_VALUE)
            break;
        PROCESSENTRY32 pe;
        pe.dwSize = sizeof pe;
        for (BOOL more = Process32First(sh, &pe); more; more = Process32Next(sh, &pe)) {
            int known = 0, parent = 0;
            for (int i = 0; i < n; i++) {
                known |= tree[i] == pe.th32ProcessID;
                parent |= tree[i] == pe.th32ParentProcessID;
            }
            if (known || !parent || pe.th32ProcessID == GetCurrentProcessId() || n == 64)
                continue;
            tree[n++] = pe.th32ProcessID;
            grew = 1;
            HANDLE ph = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
            if (ph) {
                outf("WINETEST: ending process %lx (%s) the test left running\r\n", pe.th32ProcessID, pe.szExeFile);
                TerminateProcess(ph, 0xDEAD);
                WaitForSingleObject(ph, 5000);
                CloseHandle(ph);
                ended++;
            }
        }
        CloseHandle(sh);
    }
    return ended;
}

/* The failures of a test that did worse than its record, counted by the
 * source line that reported them ("file.c:1234") and the message with its
 * numbers left out (a handle, an address or an error code becomes "#").
 * The copy above shows only the first lines of a long output, so a new
 * failure among thousands of recorded ones would not show anywhere; this
 * reads the whole output once, and only then. The lines start
 * "WINETEST: failures of ", so the CI log shows them too. */
#define TALLY_MAX 600
struct tally { char key[160]; int count; };

/* "file.c:12" and the message, a run of letters and digits that holds a
 * digit (0x1F, 00400000, 120) replaced by "#" */
static void tally_key(char *key, size_t size, const char *where, size_t wlen, const char *msg)
{
    size_t k = 0;
    if (wlen > 48)
        wlen = 48;
    memcpy(key, where, wlen);
    k = wlen;
    key[k++] = ':';
    key[k++] = ' ';
    for (const char *m = msg; *m && *m != '\r' && *m != '\n' && k < size - 1;) {
        if (isalnum((unsigned char)*m)) {
            const char *e = m;
            int digit = 0;
            while (isalnum((unsigned char)*e))
                digit |= isdigit((unsigned char)*e++);
            if (digit) {
                key[k++] = '#';
            } else {
                while (m < e && k < size - 1)
                    key[k++] = *m++;
            }
            m = e;
        } else {
            key[k++] = *m++;
        }
    }
    key[k] = 0;
}

static void tally_failures(const char *outname, const char *name)
{
    static struct tally t[TALLY_MAX];
    int n = 0, total = 0, dropped = 0;
    FILE *r = fopen(outname, "r");
    if (!r)
        return;
    char line[1024], key[sizeof t[0].key];
    while (fgets(line, sizeof line, r)) {
        char *p = strstr(line, ": Test failed: ");
        if (!p)
            continue;
        total++;
        /* the source and line: the last "name.c:123" before the message,
         * after a thread prefix such as "0024:" if there is one */
        char *s = p;
        while (s > line && s[-1] != ' ' && s[-1] != '\t')
            s--;
        tally_key(key, sizeof key, s, (size_t)(p - s), p + 15);
        int i;
        for (i = 0; i < n; i++)
            if (!strcmp(t[i].key, key))
                break;
        if (i == n) {
            if (n == TALLY_MAX) {
                dropped++;
                continue;
            }
            strcpy(t[n].key, key);
            t[n].count = 0;
            n++;
        }
        t[i].count++;
    }
    fclose(r);
    outf("WINETEST: failures of %s: %d of %d kinds\r\n", name, total, n);
    for (int i = 0; i < n; i++)
        outf("WINETEST: failures of %s x%d at %s\r\n", name, t[i].count, t[i].key);
    if (dropped)
        outf("WINETEST: failures of %s: %d more of kinds beyond the first %d\r\n", name, dropped, TALLY_MAX);
}

/* The last lines of a test that crashed or ran out of time where its
 * record has a count: where it stopped, in the CI log too. */
#define TAIL_LINES 40
static void tail_output(const char *outname, const char *name)
{
    static char ring[TAIL_LINES][200];
    int n = 0;
    FILE *r = fopen(outname, "r");
    if (!r)
        return;
    char line[1024];
    while (fgets(line, sizeof line, r)) {
        line[strcspn(line, "\r\n")] = 0;
        size_t k = strlen(line);
        if (k >= sizeof ring[0])
            k = sizeof ring[0] - 1;     /* a long line is cut */
        memcpy(ring[n % TAIL_LINES], line, k);
        ring[n % TAIL_LINES][k] = 0;
        n++;
    }
    fclose(r);
    for (int i = n > TAIL_LINES ? n - TAIL_LINES : 0; i < n; i++)
        outf("WINETEST: output of %s: %s\r\n", name, ring[i % TAIL_LINES]);
}

/* how a test ended, from worst to best: NOSTART < TIMEOUT < CRASH < a count */
enum { NOSTART = -3, TIMEOUT = -2, CRASH = -1 };
static const char *const endings[] = { "nostart", "timeout", "crash" };

static int ending(const char *s)
{
    for (int i = 0; i < 3; i++)
        if (!strcmp(s, endings[i]))
            return NOSTART + i;
    return atoi(s);
}

/* how the list's record and this run compare: 1 when the run is no worse */
static int no_worse(int got, int allowed)
{
    if (allowed < 0 || got < 0)
        return got >= allowed;
    return got <= allowed;
}

static const char *say(int v, char *b)
{
    if (v < 0)
        return endings[v - NOSTART];
    sprintf(b, "%d", v);
    return b;
}

/* runs one test; returns 1 when it passed */
static int run(const char *exe, const char *test, int allowed, int secs)
{
    /* "dsound:dsound8" for DSOUND_T.EXE dsound8 */
    char name[200];
    size_t k = strcspn(exe, "_.");
    snprintf(name, sizeof name, "%.*s:%s", (int)k, exe, test);
    CharLowerA(name);
    char cmd[300], line[1024];
    snprintf(cmd, sizeof cmd, "%s %s", exe, test);
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof sa;
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    /* a file of its own for each test: on Windows 98 a child's handles
     * can outlive it for a while */
    static int seq;
    char outname[16];
    snprintf(outname, sizeof outname, "WT%03d.OUT", ++seq % 1000);
    HANDLE f = CreateFileA(outname, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        outf("WINETEST: %s: cannot make %s (%lu)\r\n", name, outname, GetLastError());
        return 0;
    }
    /* the child takes the file as its output: by STARTUPINFO on Windows,
     * by inheriting the standard handles on win98rw */
    HANDLE o = GetStdHandle(STD_OUTPUT_HANDLE), e = GetStdHandle(STD_ERROR_HANDLE);
    SetStdHandle(STD_OUTPUT_HANDLE, f);
    SetStdHandle(STD_ERROR_HANDLE, f);
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = si.hStdError = f;
    PROCESS_INFORMATION pi;
    DWORD t0 = GetTickCount();
    outf("WINETEST: %s %s\r\n", exe, test);
    BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
    DWORD err = GetLastError();
    SetStdHandle(STD_OUTPUT_HANDLE, o);
    SetStdHandle(STD_ERROR_HANDLE, e);
    if (!ok) {
        CloseHandle(f);
        outf("WINETEST: %s: does not start (error %lu) (list: %s)\r\n", name, err, say(allowed, line));
        fprintf(report, "%s %s nostart %d\n", exe, test, secs);
        outf("WINETEST-LST: %s %s nostart %d\r\n", exe, test, secs);
        return allowed == NOSTART;
    }
    int timedout = 0;
    if (live) {
        /* /L: the test's output as it comes, so that a test that stops
         * the whole system shows how far it got */
        HANDLE lh = CreateFileA(outname, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        DWORD waited = 0, got;
        char b[512];
        while (WaitForSingleObject(pi.hProcess, 500) == WAIT_TIMEOUT && (waited += 500) < (DWORD)secs * 1000)
            while (lh != INVALID_HANDLE_VALUE && ReadFile(lh, b, sizeof b - 1, &got, NULL) && got) {
                b[got] = 0;
                outf("%s", b);
            }
        if (lh != INVALID_HANDLE_VALUE)
            CloseHandle(lh);
    }
    if (WaitForSingleObject(pi.hProcess, live ? 0 : secs * 1000) == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 0xDEAD);
        WaitForSingleObject(pi.hProcess, 5000);
        timedout = 1;
    }
    DWORD code = 0, pid = pi.dwProcessId;
    GetExitCodeProcess(pi.hProcess, &code);
    end_left(pid);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(f);
    DWORD ms = GetTickCount() - t0;

    int tests = -1, fails = -1, skips = 0, lines = 0, shown = 0, noload = 0;
    /* read while the child's handle may still be open */
    FILE *r = NULL;
    HANDLE rh = CreateFileA(outname, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    int fd = rh != INVALID_HANDLE_VALUE ? _open_osfhandle((intptr_t)rh, 0) : -1;
    if (fd >= 0)
        r = _fdopen(fd, "r");
    /* a long output (a test with many failures): the first lines, then
     * only its end, where the summary is, as reading it all through DOS
     * takes minutes */
    long size = 0;
    if (r && !alllines && !fseek(r, 0, SEEK_END)) {
        size = ftell(r);
        fseek(r, 0, SEEK_SET);
    }
    while (r && fgets(line, sizeof line, r)) {
        lines++;
        if (size > 262144 && shown >= 200) {
            fseek(r, size - 16384, SEEK_SET);
            fgets(line, sizeof line, r);    /* the rest of a line cut in two */
            outf("  ... (%ld bytes in all)\r\n", size);
            size = 0;
            lines = shown;
            continue;
        }
        int t, fl, sk;
        if (summary(line, test, &t, &fl, &sk)) {
            /* the test's own summary, not that of a child it started
             * (they print one each): the line starts with the pid */
            if (strtoul(line, NULL, 16) == pid) {
                tests = t;
                fails = fl;
                skips = sk;
            }
        }
        if (strstr(line, "W32RUN: cannot load "))      /* win98rw's loader */
            noload = 1;
        if (alllines || shown < 200) {
            size_t n = strcspn(line, "\r\n");
            line[n] = 0;
            outf("  %s\r\n", line);
            shown++;
        }
    }
    if (r)
        fclose(r);
    if (lines > shown)
        outf("  ... %d more lines\r\n", lines - shown);

    int got = fails;
    if (timedout) {
        outf("WINETEST: %s: still running after %d s, ended\r\n", name, secs);
        got = TIMEOUT;
    } else if (fails < 0 && (noload || code == 0xC0000135 || code == 0xC0000142)) {
        /* Windows: a DLL is not found or does not start */
        got = NOSTART;
    } else if (fails < 0) {
        outf("WINETEST: %s: ended without a summary (exit code %lx)\r\n", name, code);
        got = CRASH;
    }
    int pass = no_worse(got, allowed);
    if (!pass && got >= 0)
        tally_failures(outname, name);
    else if (!pass)
        tail_output(outname, name);
    DeleteFileA(outname);
    char b1[16], b2[16];
    if (got >= 0)
        outf("WINETEST: %s: %d tests, %d failures, %d skipped, %lu ms", name, tests, fails, skips, ms);
    else
        outf("WINETEST: %s: %s", name, say(got, b1));
    outf(" (list: %s): %s\r\n", say(allowed, b2), !pass ? "WORSE" : got != allowed ? "better" : "same");
    fprintf(report, "%s %s %s %d\n", exe, test, say(got, b1), secs);
    outf("WINETEST-LST: %s %s %s %d\r\n", exe, test, say(got, b1), secs);
    fflush(report);
    return pass;
}

int main(int argc, char **argv)
{
    const char *list = "WINETEST.LST";
    /* the tests and the list are next to the runner (Windows 98 starts it
     * from WIN.INI's run= in another folder) */
    char dir[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, dir, sizeof dir);
    while (n && dir[n - 1] != '\\' && dir[n - 1] != ':')
        n--;
    if (n > 1 && dir[n - 1] == '\\') {
        dir[n - 1] = 0;
        SetCurrentDirectoryA(dir);
    }
    for (int i = 1; i < argc; i++) {
        if (!stricmp(argv[i], "/T"))
            testmode = 1;
        else if (!stricmp(argv[i], "/A"))
            alllines = 1;
        else if (!stricmp(argv[i], "/L"))
            live = 1;
        else
            list = argv[i];
    }
    FILE *l = fopen(list, "r");
    if (!l) {
        outf("WINETEST: FAIL: no %s\r\n", list);
        return 1;
    }
    report = fopen("WINETEST.TXT", "w");
    if (!report)
        report = stderr;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    char line[300], exe[100], test[100], rec[20];
    int failed = 0, count = 0;
    while (fgets(line, sizeof line, l)) {
        int secs = 120;
        if (line[0] == '#' || sscanf(line, "%99s %99s %19s %d", exe, test, rec, &secs) < 3)
            continue;
        count++;
        if (!strcmp(rec, "hang")) {
            outf("WINETEST: %s %s: not run, it stops the system (list: hang)\r\n", exe, test);
            fprintf(report, "%s %s hang %d\n", exe, test, secs);
            outf("WINETEST-LST: %s %s hang %d\r\n", exe, test, secs);
            continue;
        }
        if (!run(exe, test, ending(rec), secs))
            failed++;
    }
    fclose(l);
    if (report != stderr)
        fclose(report);
    if (failed)
        outf("WINETEST: FAIL: %d of %d tests\r\n", failed, count);
    else
        outf("WINETEST: PASS (%d tests)\r\n", count);
    return failed;
}
