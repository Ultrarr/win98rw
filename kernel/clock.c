/* SPDX-License-Identifier: GPL-2.0-or-later
 * The file system's clock and its calendar: the time from the RTC at boot,
 * counted on by the timer, as DOS dates and times (date << 16 | time) and
 * as FILETIMEs. The kernel keeps local time: a FILETIME made here is the
 * local time taken as UTC. */
#include "kernel.h"
#include "kfs.h"
#include "ifs.h"

static u32 clock_base;              /* seconds since 1980-01-01 at clock_ms */
static u32 clock_ms;

/* the days of a year before each month, not in a leap year */
static const u16 mdays[13] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365 };

static u32 leap(u32 y) { return y % 4 == 0 && (y % 100 || y % 400 == 0); }
static u32 before(u32 y, u32 m) { return mdays[m - 1] + (m > 2 ? leap(y) : 0); }

/* days since 1 January 1601, where FILETIME begins */
static u32 days_of(u32 y, u32 m, u32 d)
{
    u32 n = y - 1601;
    return n * 365 + n / 4 - n / 100 + n / 400 + before(y, m) + d - 1;
}
#define DAYS_1980 138426u           /* days_of(1980, 1, 1) */

/* days since 1 January 1980 and seconds of the day as a DOS date and time */
static u32 dos_datetime(u32 days, u32 sec)
{
    static u32 last;                /* the day asked for last, mostly today, and its date: days << 16 | date */
    u32 y = 1980, m = 12, day = days, time = sec / 3600 << 11 | sec / 60 % 60 << 5 | sec % 60 / 2;
    if (last && last >> 16 == days)
        return last << 16 | time;
    for (; days >= 365 + leap(y); y++)
        days -= 365 + leap(y);
    if (y > 2107)
        y = 2107;                   /* the last year DOS has */
    while (m > 1 && days < before(y, m))
        m--;
    u32 date = (y - 1980) << 9 | m << 5 | (days - before(y, m) + 1);
    if (day < 0x10000)
        last = day << 16 | date;
    return date << 16 | time;
}

static u32 bcd(u8 v, int binary) { return binary ? v : (v >> 4) * 10 + (v & 15); }
static u8 cmos(u8 r) { outb(0x70, (u8)(0x80 | r)); return inb(0x71); }

/* At boot, and after the machine slept (apm.c): the time from the RTC;
 * seconds since 1980-01-01 */
COLD u32 kfs_clock_reset(void)
{
    for (u32 i = 0; i < 100000 && (cmos(0x0A) & 0x80); i++)
        ;
    u8 b = cmos(0x0B);
    int bin = b & 4;
    u32 s = bcd(cmos(0), bin), mi = bcd(cmos(2), bin), hr = cmos(4);
    int pm = !(b & 2) && (hr & 0x80);
    hr = bcd(hr & 0x7F, bin);
    if (!(b & 2)) {
        hr %= 12;
        if (pm)
            hr += 12;
    }
    u32 d = bcd(cmos(7), bin), mo = bcd(cmos(8), bin), y = bcd(cmos(9), bin), c = bcd(cmos(0x32), bin);
    y += (c >= 19 && c <= 21) ? c * 100 : (y < 80 ? 2000 : 1900);
    outb(0x70, 0x0D);               /* NMI back on, index on a harmless register */
    if (y < 1980 || y > 2107 || !mo || mo > 12 || !d || d > 31 || hr > 23 || mi > 59 || s > 59) {
        y = 2026, mo = 1, d = 1, hr = mi = s = 0;
    }
    clock_base = (days_of(y, mo, d) - DAYS_1980) * 86400 + hr * 3600 + mi * 60 + s;
    clock_ms = vtd_ms();
    return clock_base;
}

/* the time as the file system has it now: seconds since 1980-01-01, and
 * the milliseconds of the second */
u32 kfs_clock_ms(u32 *ms)
{
    u32 d = vtd_ms() - clock_ms;
    *ms = d % 1000;
    return clock_base + d / 1000;
}

u32 kfs_clock_now(void)
{
    u32 ms;
    return kfs_clock_ms(&ms);
}

/* the DOS time `ahead` seconds from now; hund (or NULL): the hundredths of
 * a second in the two-second step it is in now */
u32 dos_now(u32 ahead, u32 *hund)
{
    u32 ms, t = kfs_clock_ms(&ms);
    if (hund)
        *hund = (t & 1) * 100 + ms / 10;
    t += ahead;
    return dos_datetime(t / 86400, t % 86400);
}

void fat_stamp(u16 *date, u16 *time)
{
    u32 t = dos_now(0, NULL);
    *date = (u16)(t >> 16);
    *time = (u16)t;
}

/* ------------------------------------------------------------ FILETIMEs */

/* n / d with a 32-bit divisor (no 64-bit division in the kernel) */
u64 div32(u64 n, u32 d, u32 *rem)
{
    u32 hi = (u32)(n >> 32), lo = (u32)n, qh = hi / d, r = hi % d, ql;
    __asm__("divl %4" : "=a"(ql), "=d"(r) : "a"(lo), "d"(r), "rm"(d));
    if (rem)
        *rem = r;
    return (u64)qh << 32 | ql;
}

/* 0 for no date */
u64 ifs_dos_to_ft(u32 datetime)
{
    u32 date = datetime >> 16, time = datetime & 0xFFFF, m = (date >> 5) & 15, d = date & 31;
    if (!date)
        return 0;
    u32 days = days_of(1980 + (date >> 9), m >= 1 && m <= 12 ? m : 1, d ? d : 1);
    u64 s = (u64)days * 86400 + (time >> 11) * 3600 + ((time >> 5) & 63) * 60 + (time & 31) * 2;
    return s * 10000000u;
}

/* 0 for 0; a time DOS cannot have is the first day it can */
u32 ifs_ft_to_dos(u32 lo, u32 hi)
{
    if (!(lo | hi))
        return 0;
    u32 sec, days = (u32)div32(div32((u64)hi << 32 | lo, 10000000u, NULL), 86400, &sec);
    return days < DAYS_1980 ? 0x00210000 : dos_datetime(days - DAYS_1980, sec);
}
