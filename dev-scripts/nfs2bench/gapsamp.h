/* Optional client samples in long gaps, for a single game on a test VM.
 * Include only from ddrap.c. See gapsamp.asm for the timer interface.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <tlhelp32.h>

#ifndef NFS2_GAPS
#error NFS2_SAMPLE requires NFS2_GAPS
#endif

static HANDLE sampler = INVALID_HANDLE_VALUE;
static DWORD module_mask, sample_error;
static struct interval { DWORD start, ticks; } intervals[128];
static DWORD nintervals, interval_overflow;

static void start_sampler(void)
{
    static const char *const names[] = {
        NULL, "KERNEL32.DLL", "USER32.DLL", "GDI32.DLL", "WINMM.DLL", "DDRAW.DLL", "DDRAP.DLL"
    };
    struct {
        DWORD cs;
        struct { DWORD base, size; } mod[7];
    } input = {0};
    WORD cs;
    __asm__ volatile("mov %%cs,%0" : "=r"(cs));
    input.cs = cs;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        sample_error = 1;
        return;
    }
    MODULEENTRY32 entry;
    entry.dwSize = sizeof entry;
    for (BOOL more = Module32First(snap, &entry); more; more = Module32Next(snap, &entry)) {
        for (int i = 0; i < 7; i++) {
            if (entry.hModule != GetModuleHandleA(names[i]) || !entry.modBaseSize)
                continue;
            input.mod[i].base = (DWORD)entry.modBaseAddr;
            input.mod[i].size = entry.modBaseSize;
            module_mask |= 1u << i;
        }
    }
    CloseHandle(snap);
    if (!(module_mask & 1)) {
        sample_error = 2;
        return;
    }
    sampler = CreateFileA("\\\\.\\GAPSAMP.VXD", 0, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (sampler == INVALID_HANDLE_VALUE) {
        sample_error = 3;
        return;
    }
    DWORD got;
    if (!DeviceIoControl(sampler, 1, &input, sizeof input, NULL, 0, &got, NULL))
        sample_error = 4;
}

static void record_interval(DWORD start, DWORD ticks)
{
    if (nintervals == sizeof intervals / sizeof intervals[0]) {
        interval_overflow = 1;
        return;
    }
    intervals[nintervals++] = (struct interval){start, ticks};
}

static int report_samples(char *s)
{
    static struct {
        DWORD count, lost;
        struct { DWORD tsc, group; } points[1024];
    } samples;
    DWORD hits[8] = {0}, got, total = 0, error = sample_error;
    if (!sample_error) {
        if (!DeviceIoControl(sampler, 2, NULL, 0, &samples, sizeof samples, &got, NULL)
            || samples.count > 1024 || got != 8 + 8 * samples.count) {
            error = 6;
        } else if (interval_overflow) {
            error = 5;
        } else if (samples.lost) {
            /* The intro can leave several seconds between reports.
             * Reject that interval but continue draining the timer. */
            error = 8;
        } else {
            total = samples.count;
            /* Samples and gaps are chronological. In a steady race a
             * report interval fits within half the low TSC word's range. */
            DWORD j = 0;
            for (DWORD i = 0; i < total && j < nintervals; i++) {
                DWORD t = samples.points[i].tsc, group = samples.points[i].group;
                if (group >= 8) {
                    error = 7;
                    break;
                }
                while (j < nintervals && (LONG)(t - intervals[j].start - intervals[j].ticks) >= 0)
                    j++;
                if (j < nintervals && t - intervals[j].start < intervals[j].ticks)
                    hits[group]++;
            }
        }
    }
    nintervals = interval_overflow = 0;
    return wsprintfA(s, " %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu\r\n",
                     error, module_mask, total, hits[0], hits[1], hits[2], hits[3],
                     hits[4], hits[5], hits[6], hits[7]);
}
