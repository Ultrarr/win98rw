/* KERNEL32.DLL for win98rw: number, currency, date, time and calendar
 * formats of a locale (the locales themselves are in nls.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

static UINT loc_int(LCID lcid, LCTYPE t, UINT def)
{
    char b[16];
    if (!GetLocaleInfoA(lcid, t, b, sizeof b))
        return def;
    UINT v = 0;
    for (char *p = b; *p >= '0' && *p <= '9'; p++)
        v = v * 10 + (UINT)(*p - '0');
    return v;
}

/* "1234567.891" -> "1 234 567,89" by the locale or the caller's format */
EXPORT int WINAPI GetNumberFormatA(LCID lcid, DWORD flags, LPCSTR value, const NUMBERFMTA *f, LPSTR out, int n)
{
    char dec[8], thou[8], grp[16];
    NUMBERFMTA lf;
    if (!value || n < 0 || (n && !out)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!f) {
        lf.NumDigits = loc_int(lcid, LOCALE_IDIGITS, 2);
        lf.LeadingZero = loc_int(lcid, LOCALE_ILZERO, 1);
        if (!GetLocaleInfoA(lcid, LOCALE_SGROUPING, grp, sizeof grp))
            strcpy_(grp, "3;0");
        lf.Grouping = (UINT)(grp[0] >= '0' && grp[0] <= '9' ? grp[0] - '0' : 3);
        if (!GetLocaleInfoA(lcid, LOCALE_SDECIMAL, dec, sizeof dec))
            strcpy_(dec, ".");
        if (!GetLocaleInfoA(lcid, LOCALE_STHOUSAND, thou, sizeof thou))
            strcpy_(thou, ",");
        lf.lpDecimalSep = dec;
        lf.lpThousandSep = thou;
        lf.NegativeOrder = loc_int(lcid, LOCALE_INEGNUMBER, 1);
        f = &lf;
    }
    /* the value: [-]digits[.digits] */
    const char *p = value;
    int neg = *p == '-';
    if (neg)
        p++;
    char ip[64], fp[64];
    u32 ni = 0, nf = 0;
    while (*p >= '0' && *p <= '9' && ni < sizeof ip - 1)
        ip[ni++] = *p++;
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9' && nf < sizeof fp - 1)
            fp[nf++] = *p++;
    }
    if (*p || (!ni && !nf)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    u32 nd = f->NumDigits < 9 ? f->NumDigits : 9;
    /* round to nd decimals */
    if (nf > nd && fp[nd] >= '5') {
        int i = (int)nd - 1, carry = 1;
        for (; i >= 0 && carry; i--) {
            if (fp[i] == '9')
                fp[i] = '0';
            else
                fp[i]++, carry = 0;
        }
        for (i = (int)ni - 1; i >= 0 && carry; i--) {
            if (ip[i] == '9')
                ip[i] = '0';
            else
                ip[i]++, carry = 0;
        }
        if (carry && ni < sizeof ip - 1) {
            memmove(ip + 1, ip, ni++);
            ip[0] = '1';
        }
    }
    while (nf < nd)
        fp[nf++] = '0';
    nf = nd;
    /* strip leading zeros of the integer part */
    u32 s = 0;
    while (s + 1 < ni && ip[s] == '0')
        s++;
    char num[160];
    u32 k = 0;
    if (ni - s == 1 && ip[s] == '0' && !f->LeadingZero && nf)
        s = ni;             /* ".5" */
    if (!ni)
        s = 0;
    u32 digits = ni - s, g = f->Grouping % 10 ? f->Grouping % 10 : 0;
    u32 tl = strlen(f->lpThousandSep ? f->lpThousandSep : "");
    for (u32 i = 0; i < digits && k < sizeof num - 8; i++) {
        num[k++] = ip[s + i];
        u32 left = digits - i - 1;
        if (g && left && left % g == 0 && k + tl < sizeof num - 8) {
            memcpy(num + k, f->lpThousandSep, tl);
            k += tl;
        }
    }
    if (!digits && f->LeadingZero)
        num[k++] = '0';
    if (nf) {
        u32 dl = strlen(f->lpDecimalSep ? f->lpDecimalSep : "");
        memcpy(num + k, f->lpDecimalSep, dl);
        k += dl;
        memcpy(num + k, fp, nf);
        k += nf;
    }
    num[k] = 0;
    /* zero is never negative */
    int allzero = 1;
    for (u32 i = 0; i < k; i++)
        if (num[i] >= '1' && num[i] <= '9')
            allzero = 0;
    if (allzero)
        neg = 0;
    char res[180];
    const char *pre = "", *post = "";
    if (neg) {
        static const char *const pres[] = { "(", "-", "- ", "", "" }, *const posts[] = { ")", "", "", "-", " -" };
        UINT o = f->NegativeOrder < 5 ? f->NegativeOrder : 1;
        pre = pres[o];
        post = posts[o];
    }
    u32 rl = 0;
    for (const char *q = pre; *q; q++) res[rl++] = *q;
    memcpy(res + rl, num, k);
    rl += k;
    for (const char *q = post; *q; q++) res[rl++] = *q;
    res[rl] = 0;
    if (!n)
        return (int)rl + 1;
    if ((u32)n <= rl) {
        SETERR(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    memcpy(out, res, rl + 1);
    return (int)rl + 1;
}

/* --------------------------------------------- dates, times, calendars */

static BOOL enum_fmt(void *fn, LCID lcid, const LCTYPE *types, int n, int ex)
{
    if (!fn) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    char b[80];
    for (int i = 0; i < n; i++) {
        if (!GetLocaleInfoA(lcid, types[i], b, sizeof b))
            continue;
        BOOL go = ex ? ((DATEFMT_ENUMPROCEXA)fn)(b, CAL_GREGORIAN) : ((DATEFMT_ENUMPROCA)fn)(b);
        if (!go)
            break;
    }
    return TRUE;
}

EXPORT BOOL WINAPI EnumDateFormatsA(DATEFMT_ENUMPROCA fn, LCID lcid, DWORD flags)
{
    LCTYPE t = flags & DATE_LONGDATE ? LOCALE_SLONGDATE : LOCALE_SSHORTDATE;
    return enum_fmt((void *)fn, lcid, &t, 1, 0);
}
EXPORT BOOL WINAPI EnumDateFormatsExA(DATEFMT_ENUMPROCEXA fn, LCID lcid, DWORD flags)
{
    LCTYPE t = flags & DATE_LONGDATE ? LOCALE_SLONGDATE : LOCALE_SSHORTDATE;
    return enum_fmt((void *)fn, lcid, &t, 1, 1);
}
EXPORT BOOL WINAPI EnumTimeFormatsA(TIMEFMT_ENUMPROCA fn, LCID lcid, DWORD flags)
{
    (void)flags;
    LCTYPE t = LOCALE_STIMEFORMAT;
    return enum_fmt((void *)fn, lcid, &t, 1, 0);
}

/* Only the Gregorian calendar (CAL_GREGORIAN, 1), as an English or
 * Russian Windows 98 has; the names come from the locale. */
static LCTYPE cal_lctype(CALTYPE t)
{
    if (t >= CAL_SDAYNAME1 && t <= CAL_SDAYNAME7)
        return LOCALE_SDAYNAME1 + (t - CAL_SDAYNAME1);
    if (t >= CAL_SABBREVDAYNAME1 && t <= CAL_SABBREVDAYNAME7)
        return LOCALE_SABBREVDAYNAME1 + (t - CAL_SABBREVDAYNAME1);
    if (t >= CAL_SMONTHNAME1 && t <= CAL_SMONTHNAME12)
        return LOCALE_SMONTHNAME1 + (t - CAL_SMONTHNAME1);
    if (t >= CAL_SABBREVMONTHNAME1 && t <= CAL_SABBREVMONTHNAME12)
        return LOCALE_SABBREVMONTHNAME1 + (t - CAL_SABBREVMONTHNAME1);
    switch (t) {
    case CAL_SSHORTDATE: return LOCALE_SSHORTDATE;
    case CAL_SLONGDATE: return LOCALE_SLONGDATE;
    }
    return 0;
}

/* v as text; its length */
static int decimal(char *b, DWORD v)
{
    char d[12];
    int k = 0;
    do d[k++] = (char)('0' + v % 10); while (v /= 10);
    for (int i = 0; i < k; i++)
        b[i] = d[k - 1 - i];
    b[k] = 0;
    return k;
}

/* The last year that two digits mean. SetCalendarInfo keeps it, the same
 * for every calendar and locale. */
#define YEAR_KEY "Control Panel\\International\\Calendars\\TwoDigitYearMax"
#define YEAR_MAX 2029

static DWORD two_digit_year_max(void)
{
    char b[8];
    DWORD v = 0;
    if (k32_reg_str(HKEY_CURRENT_USER, YEAR_KEY, "1", b, sizeof b))
        for (const char *p = b; *p >= '0' && *p <= '9'; p++)
            v = v * 10 + (DWORD)(*p - '0');
    return v >= 99 && v <= 9999 ? v : YEAR_MAX;
}

/* Windows 98 sets nothing but that year; a text that is no number sets
 * the standard one again */
EXPORT BOOL WINAPI SetCalendarInfoA(LCID lcid, CALID cal, CALTYPE t, LPCSTR s)
{
    char b[8];
    DWORD v = 0;
    u32 n = 0;
    if (!IsValidLocale(lcid, LCID_INSTALLED) || !s || !*s || !cal || cal > CAL_GREGORIAN_XLIT_FRENCH) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if ((t & ~(CAL_NOUSEROVERRIDE | CAL_USE_CP_ACP)) != CAL_ITWODIGITYEARMAX) {
        SETERR(ERROR_INVALID_FLAGS);
        return FALSE;
    }
    for (; s[n] >= '0' && s[n] <= '9' && n < 5; n++)
        v = v * 10 + (DWORD)(s[n] - '0');
    if (!n)
        v = YEAR_MAX;
    if (v < 99 || v > 9999) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    decimal(b, v);
    DWORD e = k32_reg_set(HKEY_CURRENT_USER, YEAR_KEY, "1", b);
    if (e)
        SETERR(e);
    return !e;
}

EXPORT int WINAPI GetCalendarInfoA(LCID lcid, CALID cal, CALTYPE t, LPSTR out, int n, LPDWORD val)
{
    int num = (t & CAL_RETURN_NUMBER) != 0;
    t &= ~(CAL_RETURN_NUMBER | CAL_NOUSEROVERRIDE | CAL_USE_CP_ACP);
    if (cal != CAL_GREGORIAN && cal != ENUM_ALL_CALENDARS) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (t == CAL_ICALINTVALUE || t == CAL_ITWODIGITYEARMAX) {
        DWORD v = t == CAL_ICALINTVALUE ? CAL_GREGORIAN : two_digit_year_max();
        if (num) {
            if (!val) {
                SETERR(ERROR_INVALID_PARAMETER);
                return 0;
            }
            *val = v;
            return sizeof(DWORD);
        }
        char b[8];
        int k = decimal(b, v);
        if (n && out)
            lstrcpynA(out, b, n);
        return k + 1;
    }
    if (t == CAL_SCALNAME) {
        if (n && out)
            lstrcpynA(out, "Gregorian Calendar", n);
        return 19;
    }
    if (t == CAL_SERASTRING) {
        if (n && out)
            out[0] = 0;
        return 1;
    }
    LCTYPE lt = cal_lctype(t);
    if (!lt) {
        SETERR(ERROR_INVALID_FLAGS);
        return 0;
    }
    return GetLocaleInfoA(lcid, lt, out, n);
}

EXPORT BOOL WINAPI EnumCalendarInfoA(CALINFO_ENUMPROCA fn, LCID lcid, CALID cal, CALTYPE t)
{
    char b[80];
    if (!fn) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if ((cal == CAL_GREGORIAN || cal == ENUM_ALL_CALENDARS) && GetCalendarInfoA(lcid, CAL_GREGORIAN, t, b, sizeof b, NULL))
        fn(b);
    return TRUE;
}

EXPORT BOOL WINAPI EnumCalendarInfoExA(CALINFO_ENUMPROCEXA fn, LCID lcid, CALID cal, CALTYPE t)
{
    char b[80];
    if (!fn) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if ((cal == CAL_GREGORIAN || cal == ENUM_ALL_CALENDARS) && GetCalendarInfoA(lcid, CAL_GREGORIAN, t, b, sizeof b, NULL))
        fn(b, CAL_GREGORIAN);
    return TRUE;
}

/* --------------------------------------------------- currency format
 * The number is formatted by GetNumberFormatA (digits, grouping,
 * separators); the symbol and the sign go around it by the 4 positive
 * and 16 negative orders of the SDK's CURRENCYFMT. */
static UINT loc_num(LCID lcid, LCTYPE t, UINT def)
{
    char b[16];
    if (!GetLocaleInfoA(lcid, t, b, sizeof b) || b[0] < '0' || b[0] > '9')
        return def;
    UINT v = 0;
    for (char *p = b; *p >= '0' && *p <= '9'; p++)
        v = v * 10 + (UINT)(*p - '0');
    return v;
}

EXPORT int WINAPI GetCurrencyFormatA(LCID lcid, DWORD flags, LPCSTR value, const CURRENCYFMTA *f, LPSTR out, int n)
{
    char dec[8], thou[8], grp[16], sym[16];
    CURRENCYFMTA lf;
    if (!value || n < 0 || (n && !out) || (f && (flags & LOCALE_NOUSEROVERRIDE))) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!f) {
        lf.NumDigits = loc_num(lcid, LOCALE_ICURRDIGITS, 2);
        lf.LeadingZero = loc_num(lcid, LOCALE_ILZERO, 1);
        if (!GetLocaleInfoA(lcid, LOCALE_SMONGROUPING, grp, sizeof grp))
            grp[0] = '3', grp[1] = 0;
        lf.Grouping = (UINT)(grp[0] - '0');
        if (!GetLocaleInfoA(lcid, LOCALE_SMONDECIMALSEP, dec, sizeof dec))
            dec[0] = '.', dec[1] = 0;
        if (!GetLocaleInfoA(lcid, LOCALE_SMONTHOUSANDSEP, thou, sizeof thou))
            thou[0] = ',', thou[1] = 0;
        if (!GetLocaleInfoA(lcid, LOCALE_SCURRENCY, sym, sizeof sym))
            sym[0] = '$', sym[1] = 0;
        lf.lpDecimalSep = dec;
        lf.lpThousandSep = thou;
        lf.lpCurrencySymbol = sym;
        lf.NegativeOrder = loc_num(lcid, LOCALE_INEGCURR, 0);
        lf.PositiveOrder = loc_num(lcid, LOCALE_ICURRENCY, 0);
        f = &lf;
    }
    if (f->PositiveOrder > 3 || f->NegativeOrder > 15) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int neg = value[0] == '-';
    NUMBERFMTA nf = { f->NumDigits, f->LeadingZero, f->Grouping, f->lpDecimalSep, f->lpThousandSep, 0 };
    char num[96], res[160];
    if (!GetNumberFormatA(lcid, 0, value + neg, &nf, num, sizeof num))
        return 0;
    /* $ = symbol, n = number, - = sign, space and brackets as listed */
    static const char *const pos[4] = { "$n", "n$", "$ n", "n $" };
    static const char *const negs[16] = { "($n)", "-$n", "$-n", "$n-", "(n$)", "-n$", "n-$", "n$-",
                                          "-n $", "-$ n", "n $-", "$ n-", "$ -n", "n- $", "($ n)", "(n $)" };
    const char *pat = neg ? negs[f->NegativeOrder] : pos[f->PositiveOrder];
    char *o = res;
    for (const char *p = pat; *p; p++) {
        const char *s = *p == '$' ? f->lpCurrencySymbol : *p == 'n' ? num : NULL;
        if (s)
            while (*s && o < res + sizeof res - 1)
                *o++ = *s++;
        else if (o < res + sizeof res - 1)
            *o++ = *p;
    }
    *o = 0;
    int len = lstrlenA(res) + 1;
    if (!n)
        return len;
    if (len > n) {
        SETERR(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    memcpy(out, res, (u32)len);
    return len;
}
