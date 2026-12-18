/* CDAPROBE.EXE - the PLAY AUDIO MSF range that MCI cdaudio sends to the
 * drive for a play from one track to the next, Windows 98 and win98rw.
 * Plays "from 3 to 4" (TMSF) and "from 3 to 3:00:02:00" for two seconds
 * each; the emulator logs the commands (86Box with CDPLAYLOG, see
 * docs/TESTING.md). Answers go to C:\CDAPROBE.LOG and port E9h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>

static HANDLE log_file;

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
    wsprintfA(line, "CDAPROBE: %s = %lu '%s'", cmd, (unsigned long)e, ret);
    note(line);
}

void __stdcall start(void)
{
    log_file = CreateFileA("C:\\CDAPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (log_file == INVALID_HANDLE_VALUE)
        log_file = NULL;
    else
        SetFilePointer(log_file, 0, NULL, FILE_END);
    mci("open cdaudio alias cd wait");
    mci("set cd time format tmsf wait");
    mci("play cd from 3 to 4");
    Sleep(2000);
    mci("stop cd wait");
    mci("play cd from 3 to 3:00:02:00");
    Sleep(3000);
    mci("status cd mode");
    mci("close cd wait");
    note("CDAPROBE: done");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(0);
}
