/* KERNEL32.DLL for win98rw: the clock and time conversions. The clock is
 * DOS's and keeps local time; no time zone is known, so UTC is local time.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

EXPORT VOID WINAPI GetLocalTime(LPSYSTEMTIME t)
{
    struct rm r = { 0 };
    r.eax = 0x2A00;
    dos(&r);
    t->wYear = (WORD)r.ecx;
    t->wMonth = (WORD)(r.edx >> 8 & 0xFF);
    t->wDay = (WORD)(r.edx & 0xFF);
    t->wDayOfWeek = (WORD)(r.eax & 0xFF);
    memset(&r, 0, sizeof r);
    r.eax = 0x2C00;
    dos(&r);
    t->wHour = (WORD)(r.ecx >> 8 & 0xFF);
    t->wMinute = (WORD)(r.ecx & 0xFF);
    t->wSecond = (WORD)(r.edx >> 8 & 0xFF);
    t->wMilliseconds = (WORD)((r.edx & 0xFF) * 10);
}

EXPORT VOID WINAPI GetSystemTime(LPSYSTEMTIME t) { GetLocalTime(t); }   /* DOS keeps local time */

EXPORT BOOL WINAPI SystemTimeToFileTime(const SYSTEMTIME *st, LPFILETIME ft)
{
    static const u16 cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    u32 y = st->wYear, m = st->wMonth;
    if (m < 1 || m > 12 || y < 1601)
        return FALSE;
    u32 days = (y - 1601) * 365 + (y - 1601) / 4 - (y - 1601) / 100 + (y - 1601) / 400 + cum[m - 1] + st->wDay - 1;
    if (m > 2 && (y % 4 == 0 && (y % 100 || y % 400 == 0)))
        days++;
    u64 t = (((u64)days * 24 + st->wHour) * 60 + st->wMinute) * 60 + st->wSecond;
    t = t * 10000000 + (u64)st->wMilliseconds * 10000;
    ft->dwLowDateTime = (DWORD)t;
    ft->dwHighDateTime = (DWORD)(t >> 32);
    return TRUE;
}

EXPORT BOOL WINAPI FileTimeToSystemTime(const FILETIME *ft, LPSYSTEMTIME st)
{
    u64 t = (u64)ft->dwHighDateTime << 32 | ft->dwLowDateTime;
    if (t >> 63)
        return FALSE;
    u32 ms = (u32)(t / 10000 % 1000);
    u64 secs = t / 10000000;
    u32 days = (u32)(secs / 86400), rest = (u32)(secs % 86400);
    st->wHour = (WORD)(rest / 3600);
    st->wMinute = (WORD)(rest / 60 % 60);
    st->wSecond = (WORD)(rest % 60);
    st->wMilliseconds = (WORD)ms;
    st->wDayOfWeek = (WORD)((days + 1) % 7);       /* 1 Jan 1601 was a Monday */
    u32 y = 1601;
    u32 n400 = days / 146097; days %= 146097; y += n400 * 400;
    u32 n100 = days / 36524; if (n100 == 4) n100 = 3; days -= n100 * 36524; y += n100 * 100;
    u32 n4 = days / 1461; days %= 1461; y += n4 * 4;
    u32 n1 = days / 365; if (n1 == 4) n1 = 3; days -= n1 * 365; y += n1;
    static const u8 ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int leap = y % 4 == 0 && (y % 100 || y % 400 == 0);
    u32 m = 0;
    for (; m < 12; m++) {
        u32 l = ml[m] + (m == 1 && leap);
        if (days < l)
            break;
        days -= l;
    }
    st->wYear = (WORD)y;
    st->wMonth = (WORD)(m + 1);
    st->wDay = (WORD)(days + 1);
    return TRUE;
}

/* DOS keeps local time, so file times already are local */
EXPORT BOOL WINAPI FileTimeToLocalFileTime(const FILETIME *in, LPFILETIME out) { *out = *in; return TRUE; }
EXPORT BOOL WINAPI LocalFileTimeToFileTime(const FILETIME *in, LPFILETIME out) { *out = *in; return TRUE; }

/* DOS date: bits 15-9 year since 1980, 8-5 month, 4-0 day; DOS time:
 * 15-11 hours, 10-5 minutes, 4-0 seconds / 2. The FILETIME is local, as
 * the DOS date is. */
static SYSTEMTIME dos_fields(u16 date, u16 time)
{
    SYSTEMTIME st = { 0 };
    st.wYear = (WORD)(1980 + (date >> 9));
    st.wMonth = (WORD)(date >> 5 & 15);
    st.wDay = (WORD)(date & 31);
    st.wHour = (WORD)(time >> 11);
    st.wMinute = (WORD)(time >> 5 & 63);
    st.wSecond = (WORD)((time & 31) * 2);
    return st;
}

EXPORT BOOL WINAPI DosDateTimeToFileTime(WORD date, WORD time, LPFILETIME ft)
{
    SYSTEMTIME st = dos_fields(date, time);
    if (!st.wDay || st.wHour > 23 || st.wMinute > 59 || st.wSecond > 59 || !SystemTimeToFileTime(&st, ft))
        return fail(ERROR_INVALID_PARAMETER);
    return TRUE;
}

LOCALCALL void dos_to_ft(u16 date, u16 time, LPFILETIME ft)
{
    /* a folder's files, three times each: without the general way's divisions */
    static const u16 before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    u32 h = time >> 11, min = time >> 5 & 63, sec = (time & 31u) * 2;
    u32 y = date >> 9, m = (date >> 5 & 15u) - 1, d = (date & 31u) - 1;    /* from 1980, 0, 0 */
    if (d < 28 && m < 12 && y < 120 && h < 24 && min < 60 && sec < 60) {
        /* 138426 days from 1601 to 1980; every fourth year is a leap year until 2100 */
        u32 days = 138426 + y * 365 + (y + 3) / 4 + before[m] + (m > 1 && !(y & 3)) + d;
        u64 t = days * 864000000000ull + ((h * 60 + min) * 60 + sec) * 10000000ull;
        ft->dwLowDateTime = (DWORD)t;
        ft->dwHighDateTime = (DWORD)(t >> 32);
        return;
    }
    SYSTEMTIME st = dos_fields(date, time);
    if (!st.wDay || !SystemTimeToFileTime(&st, ft))
        ft->dwLowDateTime = ft->dwHighDateTime = 0;
}

/* A directory entry's times (date << 16 | time; cms: 10 ms units on top of
 * the creation time). One that the entry does not have is 0. */
void file_times(u32 wdt, u32 cdt, u32 cms, u32 adate, LPFILETIME made, LPFILETIME used, LPFILETIME written)
{
    dos_to_ft((u16)(wdt >> 16), (u16)wdt, written);
    if (cdt == wdt)                 /* not written to since */
        *made = *written;
    else
        dos_to_ft((u16)(cdt >> 16), (u16)cdt, made);
    dos_to_ft((u16)adate, 0, used);
    if (cms < 200 && (made->dwLowDateTime || made->dwHighDateTime)) {
        u32 lo = made->dwLowDateTime + cms * 100000u;
        made->dwHighDateTime += lo < made->dwLowDateTime;
        made->dwLowDateTime = lo;
    }
}

EXPORT VOID WINAPI GetSystemTimeAsFileTime(LPFILETIME ft)
{
    SYSTEMTIME st;
    GetSystemTime(&st);
    SystemTimeToFileTime(&st, ft);
}

EXPORT LONG WINAPI CompareFileTime(const FILETIME *a, const FILETIME *b)
{
    u64 x = (u64)a->dwHighDateTime << 32 | a->dwLowDateTime;
    u64 y = (u64)b->dwHighDateTime << 32 | b->dwLowDateTime;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* the clock keeps local time and no zone is known: UTC is local time */
EXPORT DWORD WINAPI GetTimeZoneInformation(LPTIME_ZONE_INFORMATION tz)
{
    if (tz)
        memset(tz, 0, sizeof *tz);
    return TIME_ZONE_ID_UNKNOWN;
}

EXPORT BOOL WINAPI SetTimeZoneInformation(const TIME_ZONE_INFORMATION *tz) { return TRUE; }

EXPORT BOOL WINAPI SystemTimeToTzSpecificLocalTime(const TIME_ZONE_INFORMATION *tz, const SYSTEMTIME *in, LPSYSTEMTIME out)
{
    if (!in || !out)
        return FALSE;
    FILETIME ft;
    if (!SystemTimeToFileTime(in, &ft))
        return FALSE;
    u64 t = (u64)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
    if (tz)
        t -= (u64)(s64)tz->Bias * 600000000ll;
    ft.dwLowDateTime = (DWORD)t;
    ft.dwHighDateTime = (DWORD)(t >> 32);
    return FileTimeToSystemTime(&ft, out);
}

EXPORT BOOL WINAPI FileTimeToDosDateTime(const FILETIME *ft, LPWORD date, LPWORD time)
{
    SYSTEMTIME st;
    if (!ft || !date || !time || !FileTimeToSystemTime(ft, &st) || st.wYear < 1980 || st.wYear > 2107)
        return fail(ERROR_INVALID_DATA);
    *date = (WORD)((st.wYear - 1980) << 9 | st.wMonth << 5 | st.wDay);
    *time = (WORD)(st.wHour << 11 | st.wMinute << 5 | st.wSecond / 2);
    return TRUE;
}

/* the DOS clock (INT 21h 2Bh, 2Dh), which sets the CMOS clock as well */
EXPORT BOOL WINAPI SetLocalTime(const SYSTEMTIME *t)
{
    struct rm r = { 0 };
    r.eax = 0x2B00;
    r.ecx = t->wYear;
    r.edx = (u32)t->wMonth << 8 | t->wDay;
    dos(&r);
    if (r.eax & 0xFF)
        return fail(ERROR_INVALID_PARAMETER);
    memset(&r, 0, sizeof r);
    r.eax = 0x2D00;
    r.ecx = (u32)t->wHour << 8 | t->wMinute;
    r.edx = (u32)t->wSecond << 8 | (t->wMilliseconds / 10);
    dos(&r);
    if (r.eax & 0xFF)
        return fail(ERROR_INVALID_PARAMETER);
    return TRUE;
}
