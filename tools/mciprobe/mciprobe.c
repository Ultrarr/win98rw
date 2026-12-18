/* MCIPROBE.EXE - the device IDs that MCI gives out, Windows 98 and
 * win98rw: several devices of different types open at once (cdaudio,
 * waveaudio, sequencer), a device closed and opened again, and a second
 * process that opens a device while the first keeps its own. Answers go
 * to C:\MCIPROBE.LOG (appended) and port E9h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>

static HANDLE log_file;
static int child;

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

static void mci(const char *cmd)
{
    char ret[64], line[160];
    ret[0] = 0;
    MCIERROR e = mciSendStringA(cmd, ret, sizeof ret, NULL);
    wsprintfA(line, "MCIPROBE%s: %s = %lu '%s'", child ? " child" : "", cmd, (unsigned long)e, ret);
    note(line);
}

static void id_of(const char *alias)
{
    char line[96];
    wsprintfA(line, "MCIPROBE%s: mciGetDeviceID(%s) = %u", child ? " child" : "", alias,
              (unsigned)mciGetDeviceIDA(alias));
    note(line);
}

void __stdcall start(void)
{
    const char *cl = GetCommandLineA();
    for (const char *p = cl; *p; p++)
        if (p[0] == '/' && (p[1] == 'C' || p[1] == 'c'))
            child = 1;
    log_file = CreateFileA("C:\\MCIPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (log_file == INVALID_HANDLE_VALUE)
        log_file = NULL;
    else
        SetFilePointer(log_file, 0, NULL, FILE_END);
    if (child) {
        mci("open new type waveaudio alias cw");
        mci("open cdaudio alias cc");
        id_of("cw");
        mci("close cw");
        mci("close cc");
    } else {
        mci("open cdaudio alias a");
        mci("open new type waveaudio alias w");
        mci("open sequencer alias s");
        mci("open new type waveaudio alias w2");
        mci("open cdaudio alias b");
        id_of("a");
        id_of("w");
        id_of("w2");
        mci("close a");
        mci("open new type waveaudio alias w3");
        mci("open cdaudio alias c");
        char path[MAX_PATH + 8];
        GetModuleFileNameA(NULL, path, MAX_PATH);
        lstrcatA(path, " /C");
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        for (unsigned i = 0; i < sizeof si; i++)
            ((char *)&si)[i] = 0;
        si.cb = sizeof si;
        if (CreateProcessA(NULL, path, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 20000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else
            note("MCIPROBE: CreateProcess failed");
        mci("close all");
        mci("open new type waveaudio alias w4");
        mci("close w4");
    }
    note(child ? "MCIPROBE child: done" : "MCIPROBE: done");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(0);
}
