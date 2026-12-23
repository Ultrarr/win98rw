/* CDSWAP.EXE - what Win32 programs see when the disc in the CD-ROM drive is
 * changed, taken out, or has audio tracks, on Windows 98 and win98rw.
 *
 * The probe asks for a disc with a line "@CD load NAME" or "@CD eject" on
 * the emulator's debug console (port E9h); tools/cdswap/cddrive.py changes
 * the disc. NAME is one of the discs of tools/cdswap/mkdiscs.py: A and B
 * (data, the same file names with other contents and places), AUDIO (three
 * audio tracks), MIXED (a data track and two audio tracks), TWO (two audio
 * tracks) and PLAIN (disc A without Joliet names).
 * After each change it looks at the drive (type, label, serial number, free
 * space, the root, two files), and files and searches opened on one disc
 * are used while another is in the drive.
 *
 * Switches, on the command line or in C:\CDSWAP.ARG (WIN.INI's run= passes
 * none): S data discs changed, O the same with files left open, M MCI
 * cdaudio on the audio and the mixed disc, V the discs PLAIN and TWO, D the
 * drive's door through MCI; none = all. DOS programs: CDSWAPD.COM. The log goes to port E9h and C:\CDSWAP.LOG.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>
#include <stddef.h>

static char drv = 'D';
static char line[512];

static void note(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\CDSWAP.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        SetFilePointer(f, 0, NULL, FILE_END);
        WriteFile(f, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(f, "\r\n", 2, &n, NULL);
        CloseHandle(f);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

#define NOTE(...) (wsprintfA(line, __VA_ARGS__), note(line))

static void disc(const char *cmd)
{
    NOTE("@CD %s", cmd);
    Sleep(6000);                    /* the driver acts on the line within a second */
}

static const char *path(const char *name)
{
    static char p[MAX_PATH];
    wsprintfA(p, "%c:\\%s", drv, name);
    return p;
}

static HANDLE open_it(const char *name)
{
    SetLastError(0);
    HANDLE h = CreateFileA(path(name), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    NOTE("  open %s: %s, error %lu", name, h == INVALID_HANDLE_VALUE ? "fails" : "ok",
         h == INVALID_HANDLE_VALUE ? GetLastError() : 0);
    return h;
}

/* BIG.BIN: the dword at offset i is i, its top byte 'A' or 'B' (the disc) */
static void read_at(const char *what, HANDLE h, DWORD at)
{
    static DWORD buf[1024];
    DWORD got = 0;
    for (int i = 0; i < 1024; i++)
        buf[i] = 0;
    SetLastError(0);
    DWORD p = SetFilePointer(h, (LONG)at, NULL, FILE_BEGIN);
    BOOL ok = ReadFile(h, buf, sizeof buf, &got, NULL);
    DWORD e = ok ? 0 : GetLastError();
    int bad = 0;
    for (DWORD i = 0; i < got / 4; i++)
        bad += (buf[i] & 0xFFFFFF) != at + i * 4 || buf[i] >> 24 != buf[0] >> 24;
    NOTE("  read %s at %lu (pointer %ld): %s, %lu bytes, error %lu, disc %c, %d wrong", what, at, (LONG)p,
         ok ? "ok" : "fails", got, e, got ? (char)(buf[0] >> 24) : '-', bad);
}

static void look(const char *tag)
{
    char label[64] = "", fs[32] = "", text[64] = "";
    DWORD serial = 0, comp = 0, flags = 0, spc = 0, bps = 0, fr = 0, tot = 0, t0 = GetTickCount();
    NOTE("%s:", tag);
    NOTE("  drive type %u", GetDriveTypeA(path("")));
    SetLastError(0);
    BOOL ok = GetVolumeInformationA(path(""), label, sizeof label, &serial, &comp, &flags, fs, sizeof fs);
    NOTE("  volume: %s, error %lu, '%s' serial %08lX length %lu flags %lX %s", ok ? "ok" : "fails",
         ok ? 0 : GetLastError(), label, serial, comp, flags, fs);
    SetLastError(0);
    ok = GetDiskFreeSpaceA(path(""), &spc, &bps, &fr, &tot);
    NOTE("  space: %s, error %lu, %lu x %lu, %lu free, %lu total", ok ? "ok" : "fails", ok ? 0 : GetLastError(),
         spc, bps, fr, tot);
    WIN32_FIND_DATAA fd;
    SetLastError(0);
    HANDLE f = FindFirstFileA(path("*.*"), &fd);
    if (f == INVALID_HANDLE_VALUE)
        NOTE("  root: fails, error %lu", GetLastError());
    else {
        do {
            FILETIME lt;
            SYSTEMTIME st;
            FileTimeToLocalFileTime(&fd.ftLastWriteTime, &lt);
            FileTimeToSystemTime(&lt, &st);
            NOTE("  root: %s %lu attributes %lX", fd.cFileName, fd.nFileSizeLow, fd.dwFileAttributes);
        } while (FindNextFileA(f, &fd));
        NOTE("  root: end, error %lu", GetLastError());
        FindClose(f);
    }
    HANDLE h = open_it("ID.TXT");
    if (h != INVALID_HANDLE_VALUE) {
        DWORD got = 0;
        ok = ReadFile(h, text, sizeof text - 1, &got, NULL);
        for (DWORD i = 0; i < got; i++)
            if (text[i] < ' ')
                text[i] = 0;
        NOTE("  ID.TXT: %s, error %lu, '%s'", ok ? "ok" : "fails", ok ? 0 : GetLastError(), text);
        CloseHandle(h);
    }
    SetLastError(0);
    DWORD a = GetFileAttributesA(path("ONLYA.TXT")), ea = GetLastError();
    SetLastError(0);
    DWORD b = GetFileAttributesA(path("ONLYB.TXT")), eb = GetLastError();
    NOTE("  ONLYA.TXT %lX error %lu, ONLYB.TXT %lX error %lu", a, a == ~0ul ? ea : 0, b, b == ~0ul ? eb : 0);
    t0 = GetTickCount() - t0;
    if (t0 > 5000)
        NOTE("  (slow: more than %lu s)", t0 / 5000 * 5);
}

static void hex(const char *what, const char *name)
{
    unsigned char b[44];
    char *o = line;
    DWORD got = 0;
    HANDLE h = open_it(name);
    if (h == INVALID_HANDLE_VALUE)
        return;
    BOOL ok = ReadFile(h, b, sizeof b, &got, NULL);
    o += wsprintfA(o, "  %s: %s, %lu bytes, error %lu:", what, ok ? "ok" : "fails", got, ok ? 0 : GetLastError());
    for (DWORD i = 0; i < got; i++)
        o += wsprintfA(o, " %02X", b[i]);
    note(line);
    CloseHandle(h);
}

static void mci(const char *cmd)
{
    char ret[80] = "";
    MCIERROR e = mciSendStringA(cmd, ret, sizeof ret, NULL);
    NOTE("  mci %s = %lu '%s'", cmd, (unsigned long)e, ret);
}

static void audio(void)
{
    static const char *const ask[] = {
        "status cd media present", "status cd number of tracks", "status cd length", "status cd mode",
        "status cd length track 1", "status cd length track 2", "status cd length track 3",
        "status cd position track 1", "status cd position track 2", "status cd position track 3",
        "status cd type track 1", "status cd type track 2", "info cd identity",
    };
    mci("open cdaudio alias cd");
    mci("set cd time format msf");
    for (unsigned i = 0; i < sizeof ask / sizeof *ask; i++)
        mci(ask[i]);
    mci("set cd time format tmsf");
    mci("play cd from 2 to 3");
    Sleep(2500);
    char r[32] = "";
    mci("status cd mode");
    mciSendStringA("status cd position", r, sizeof r, NULL);
    r[8] = 0;                       /* track, minute, second */
    NOTE("  position after 2.5 s: %s", r);
    mci("pause cd");
    mci("status cd mode");
    mci("resume cd");
    mci("status cd mode");
    mci("play cd to 3");
    Sleep(1000);
    mci("status cd mode");
    mci("stop cd");
    mci("status cd mode");
}

static void swaps(void)
{
    disc("load A");
    look("S1 disc A");
    disc("load B");
    look("S2 disc B, changed at once");
    disc("eject");
    look("S3 no disc");
    disc("load A");
    look("S4 disc A after the empty drive");
    NOTE("@CD load B");
    NOTE("@CD load A");
    Sleep(8000);
    look("S5 disc A, B in between and not looked at");
}

static void open_files(void)
{
    WIN32_FIND_DATAA fd;
    disc("load A");
    note("O1 files opened on disc A");
    HANDLE a = open_it("BIG.BIN");
    read_at("A's BIG.BIN", a, 0);
    SetLastError(0);
    HANDLE f = FindFirstFileA(path("*.*"), &fd);
    NOTE("  search: %s, error %lu", f != INVALID_HANDLE_VALUE ? fd.cFileName : "fails", GetLastError());
    disc("eject");
    note("O2 no disc");
    read_at("A's BIG.BIN", a, 0);
    read_at("A's BIG.BIN", a, 600000);
    SetLastError(0);
    BOOL ok = FindNextFileA(f, &fd);
    NOTE("  search: %s, error %lu", ok ? fd.cFileName : "fails", ok ? 0 : GetLastError());
    look("O2 no disc, A's file open");
    note("O2 the disc comes while the read waits");
    note("@CD later A");
    read_at("A's BIG.BIN", a, 650000);
    disc("load A");
    note("O3 disc A again");
    read_at("A's BIG.BIN", a, 700000);
    SetLastError(0);
    ok = FindNextFileA(f, &fd);
    NOTE("  search: %s, error %lu", ok ? fd.cFileName : "fails", ok ? 0 : GetLastError());
    look("O3 disc A again");
    disc("load B");
    note("O4 disc B, A's file open");
    read_at("A's BIG.BIN", a, 800000);
    look("O4 disc B, A's file open");
    HANDLE b = open_it("BIG.BIN");
    read_at("B's BIG.BIN", b, 100000);
    read_at("A's BIG.BIN", a, 900000);
    disc("load A");
    note("O5 disc A, files of both open");
    read_at("A's BIG.BIN", a, 300000);
    read_at("B's BIG.BIN", b, 400000);
    SetLastError(0);
    ok = CloseHandle(b);
    NOTE("  close B's: %d, error %lu", ok, ok ? 0 : GetLastError());
    ok = CloseHandle(a);
    NOTE("  close A's: %d, error %lu", ok, ok ? 0 : GetLastError());
    ok = FindClose(f);
    NOTE("  close search: %d, error %lu", ok, ok ? 0 : GetLastError());
    look("O5 disc A, all closed");
}

static void discs_with_audio(void)
{
    disc("load AUDIO");
    look("M1 audio disc");
    hex("Track01.cda", "TRACK01.CDA");
    hex("Track03.cda", "TRACK03.CDA");
    audio();
    disc("load MIXED");
    note("M2 mixed disc, MCI open since the audio disc");
    mci("status cd media present");
    mci("status cd number of tracks");
    mci("close cd");
    look("M2 mixed disc");
    hex("Track02.cda", "TRACK02.CDA");
    audio();
    disc("eject");
    note("M3 no disc, MCI open");
    mci("status cd media present");
    mci("status cd mode");
    mci("status cd number of tracks");
    mci("play cd from 2");
    mci("close cd");
    disc("load A");
    look("M4 disc A after the audio discs");
    mci("open cdaudio alias cd");
    mci("status cd number of tracks");
    mci("status cd type track 1");
    mci("close cd");
}

static void other_discs(void)
{
    disc("load PLAIN");
    look("V1 disc without Joliet");
    disc("load TWO");
    look("V2 two audio tracks");
    hex("Track02.cda", "TRACK02.CDA");
    audio();
    mci("close cd");
}

static void door(void)
{
    disc("load A");
    look("D1 disc A");
    mci("open cdaudio alias cd");
    mci("status cd mode");
    mci("status cd ready");
    mci("status cd current track");
    mci("set cd door open");
    Sleep(1000);
    mci("status cd mode");
    mci("status cd ready");
    mci("status cd media present");
    mci("status cd length");
    mci("status cd position");
    mci("status cd current track");
    look("D2 door opened");
    mci("set cd door closed");
    Sleep(3000);
    mci("status cd mode");
    mci("status cd media present");
    look("D3 door closed");
    mci("close cd");
}

void __stdcall start(void)
{
    char arg[64] = "";
    DWORD got = 0;
    HANDLE h = CreateFileA("C:\\CDSWAP.ARG", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        ReadFile(h, arg, sizeof arg - 1, &got, NULL);
        CloseHandle(h);
    } else {
        const char *c = GetCommandLineA();
        while (*c && *c != ' ')
            c++;
        lstrcpynA(arg, c, sizeof arg);
    }
    int s = 0, o = 0, m = 0, v = 0, d = 0;
    for (char *c = arg; *c; c++) {
        s |= (*c | 32) == 's';
        o |= (*c | 32) == 'o';
        m |= (*c | 32) == 'm';
        v |= (*c | 32) == 'v';
        d |= (*c | 32) == 'd';
    }
    if (!s && !o && !m && !v && !d)
        s = o = m = v = d = 1;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    while (drv < 'Z' && GetDriveTypeA(path("")) != DRIVE_CDROM)
        drv++;
    NOTE("CDSWAP: drive %c:", drv);
    if (s)
        swaps();
    if (o)
        open_files();
    if (m)
        discs_with_audio();
    if (v)
        other_discs();
    if (d)
        door();
    note("CDSWAP: done");
    ExitProcess(0);
}
