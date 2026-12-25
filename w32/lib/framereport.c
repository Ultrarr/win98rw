/* Counting a program's frames and the report (framereport.h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mini.h"
#include "framereport.h"

#define REPORT "C:\\FPS.TXT"

struct framerate fc_rate;
int fc_counting;
static struct fr_updates updates;
static int mode_w, mode_h, mode_bpp, writes;
static int reported;                    /* the report has this run's first line */
static int way;                         /* how the program shows frames: only the best one counts */
static DWORD way_ms;                    /* when it last did */
enum { BY_DC, BY_DRAWING, BY_FLIPS };

static void rate_text(char *t, unsigned n, DWORD v) { snprintf_(t, n, "%u.%u", v / 10, v % 10); }

static void append(const char *t)
{
    HANDLE f = CreateFileA(REPORT, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    DWORD n;
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, t, strlen(t), &n, NULL);
    CloseHandle(f);
}

/* the rates not written yet, and before the first ones who they belong to */
static void write_samples(void)
{
    char t[FR_SAMPLES * 8 + MAX_PATH + 96];
    unsigned n = 0;
    if (!writes || !fc_rate.nsamples)
        return;
    if (!reported) {
        char name[MAX_PATH];
        SYSTEMTIME st;
        GetLocalTime(&st);
        if (!GetModuleFileNameA(NULL, name, sizeof name))
            name[0] = 0;
        n = (unsigned)snprintf_(t, sizeof t, "%s %dx%dx%d, %04u-%02u-%02u %02u:%02u\r\n", path_base(name),
                                mode_w, mode_h, mode_bpp, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
        reported = 1;
    }
    for (int i = 0; i < fc_rate.nsamples; i++) {
        char v[12];
        rate_text(v, sizeof v, fc_rate.sample[i]);
        n += (unsigned)snprintf_(t + n, sizeof t - n, "%s%s", v, i % 20 == 19 || i == fc_rate.nsamples - 1 ? "\r\n" : " ");
    }
    fc_rate.nsamples = 0;
    append(t);
}

/* the program leaves full screen, changes the mode or ends */
void fc_end(void)
{
    if (!fc_counting)
        return;
    fc_counting = 0;
    write_samples();
    if (reported) {
        char t[200], a[12], lo[12], hi[12];
        rate_text(a, sizeof a, fr_average(&fc_rate));
        rate_text(lo, sizeof lo, fc_rate.lowest);
        rate_text(hi, sizeof hi, fc_rate.highest);
        snprintf_(t, sizeof t, "average %s, lowest %s, highest %s, %u frames in %u s, %u pauses of %u s, by %s\r\n\r\n",
                  a, lo, hi, fc_rate.frames, fc_rate.ms / 1000, fc_rate.pauses, fc_rate.pause_ms / 1000,
                  way == BY_FLIPS ? "page flips" : "drawing");
        append(t);
        reported = 0;
    }
}

static void frame(int w, int h, int bpp, int write)
{
    LARGE_INTEGER t;
    if (fc_counting && (mode_w != w || mode_h != h || mode_bpp != bpp))
        fc_end();
    if (!fc_counting) {
        QueryPerformanceFrequency(&t);
        fr_begin(&fc_rate, t.LowPart);
        mode_w = w;
        mode_h = h;
        mode_bpp = bpp;
        writes = write;
        fc_counting = 1;
    }
    QueryPerformanceCounter(&t);
    if (fr_frame(&fc_rate, t.LowPart) && fc_rate.nsamples == FR_SAMPLES)
        write_samples();
}

void fc_flipped(int w, int h, int bpp, int write)
{
    frame(w, h, bpp, write);
    way = BY_FLIPS;
    way_ms = GetTickCount();
}

/* The program drew on the primary in r. A fill is no frame, as it clears
 * what comes next. A DC may stand for a line of text over the frame: it
 * counts while the program does nothing else, as drawing does while it does
 * not flip. */
void fc_updated(int w, int h, int bpp, int write, const RECT *r, enum fps_how how)
{
    DWORD now = GetTickCount();
    int by = how == FPS_BY_DC ? BY_DC : BY_DRAWING;
    if (how == FPS_CLEARED || (by < way && now - way_ms <= 1000))
        return;
    struct fr_rect u = { r->left, r->top, r->right, r->bottom };
    if (fr_update(&updates, &u, now))
        frame(w, h, bpp, write);
    way = by;
    way_ms = now;
}
