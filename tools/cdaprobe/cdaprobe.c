/* CDAPROBE.EXE - the PLAY AUDIO MSF range that MCI cdaudio sends to the
 * drive for a play from one track to the next, Windows 98 and win98rw.
 * Plays "from 3 to 4" (TMSF) and "from 3 to 3:00:02:00" for two seconds
 * each; the emulator logs the commands (86Box with CDPLAYLOG, see
 * docs/TESTING.md). Answers go to C:\CDAPROBE.LOG and port E9h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>
#include "../../tests/lib/probe.h"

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
    log_open("CDAPROBE", OPEN_ALWAYS);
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
    ExitProcess(0);
}
