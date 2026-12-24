/* SPDX-License-Identifier: GPL-2.0-or-later
 * Checks that write down what happens as one line of words for each case.
 * A program that is only these checks (ALONE) prints every line. */
static char out[4096];
static int bad;                         /* a line, or the sum of some, is another than on Windows 98 SE */

static void put(const char *s)
{
    if (len(out) + len(s) + 2 < (int)sizeof out) {
        lstrcatA(out, s);
        lstrcatA(out, " ");
    }
}
static void __attribute__((unused)) num(const char *name, long v)
{
    char b[64];
    wsprintfA(b, "%s=%lX", name, v);
    put(b);
}
static void end_words(void)
{
    int l = len(out);
    if (l)
        out[l - 1] = 0;                 /* the space after the last word */
}

#ifdef WORDS_SUM
static DWORD sum;
static void is(const char *name)
{
    end_words();
    for (const char *s = out; *s; s++)
        sum = (sum << 5) + sum + (BYTE)*s;
#ifdef ALONE
    note(name);
    note(out);
#endif
    (void)name;
    out[0] = 0;
}
/* a group's lines against the ones of Windows 98 SE, by their checksum */
static void group(const char *name, DWORD want)
{
    char t[80];
    wsprintfA(t, "%s: checksum %lX", name, sum);
#ifdef ALONE
    (void)want;
    note(t);
#else
    if (sum != want) {
        bad = 1;
        note(t);
    }
#endif
    sum = 0;
}
#else
/* the line against the one of Windows 98 SE; n: the check's number */
static void line_is(int n, const char *name, const char *want)
{
    end_words();
#ifdef ALONE
    note(name);
    note(out);
    (void)n, (void)want;
#else
    if (!same(out, want)) {
        bad = n;
        note(name);
        note(out);
        note(want);
    }
#endif
    out[0] = 0;
}
#endif
