/* APIPROBE, group masks: which files FindFirstFile and FindNextFile find
 * by a name with "*" and "?", by the long name and by the 8.3 one.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

#define DIR "C:\\APIMASK.TMP"

/* the letter of a file in the log is its place here */
static const char *const names[] = {
    "Long name.txt", "Long_name.txt", "longname.txt", "SHORT.TXT", "page.html", "OLD.HTM", "archive.tar.gz",
    "NOEXT", "Long no ext", "A", "AB", "ABC", "A.B", "a b.c", ".hidden", "Name.text", "two..dots", "x.y.z",
    "UPPER lower", "12345678.123", "123456789.1234",
};
#define NAMES (sizeof names / sizeof names[0])

static const char *const masks[] = {
    "*", "*.*", "*.", "**", "*?", "?*", "*.*.*", "*.*.", "*..", "*.?", "*.??", "*.???", "*.????", "*.*?", ".*", ".", "..", "?.", "??",
    "???", "?", "?.?", "????????.???", "????????", "?????????????", "????????.*", "????????????????????.*",
    "Long name.txt", "Long?name.txt", "long?name.*", "LONG?NAME?TXT", "?ong name.txt", "Long nam?.txt", "Long nam??.txt",
    "Long name.tx?", "Long name.txt?", "Long name.tx??", "Long name.?xt", "Long name?.txt", "*name*", "*name.txt", "* name.txt",
    "* *", "L*e.t*", "l*", "l*.", "L*x*", "long*.", "Long no*", "Long no ext.", "Long no ext.*", "Long no?ext", "*ext", "*ext.",
    "*.txt", "*.TXT", "*.txt*", "*.txt.", "*.txt ", "*.tx", "*.tx?", "*.t?t", "*.t*", "*.t*t", "*txt", "*.text", "*.tex", "*.tex?",
    "*.htm", "*.html", "*.htm?", "*.htm??", "*.ht", "*.ht?", "*.h*", "page.htm", "page.htm?", "page.html?", "page.html??", "page?.html",
    "page*", "page*.html", "*.gz", "*.tar", "*.tar.*", "*.tar.gz", "archive.*", "archive*.gz", "archive.tar", "archive?tar?gz",
    "*e.tar.g?", "a*.*z", "*z", "short", "short.", "short?txt", "short*txt", "short.txt?", "short.txt??", "short?.txt", "short??.txt",
    "s*.t?t", "SHORT.*", "SHORT.???", "SHORT.??", "noext", "noext.", "noext.*", "noext.?", "noext?", "noext??", "noext*", "no*t", "n*",
    "a", "a.", "a?", "a??", "a???", "a?.*", "a.*", "a.?", "a.??", "a.b*", "a.*b", "a*b", "a*", "a*.", "a?b", "a b.?", "?b", "ab?.", "ab*",
    ".h*", ".hidden", ".?idden", "*.hidden", "*hidden", "two.*", "two..*", "two..dot?", "*..*", "two*dots", "x.*", "x.y.*", "x.*.z",
    "x.y", "x.y.?", "x?y?z", "*.z", "upper*", "upper?lower", "* lower", "12345678.*", "123456789.*", "123456789.123", "123456789*",
    "12345678?.1234", "12345678.12?", "12345678.123?", "*.123", "*.1234", "*.123?", "*8*", "*~1*", "*~*", "*~1.txt", "LONGNA~1.TXT",
    "longna~?.txt", "longna?1.*", "page~1.htm", "page~1.*", "page~1.html", "????~1.???", "*.t~t", "nothere*", "*.nothere", "Long  name*",
    " Long name.txt*", "Long name.txt *", "Long*name*.t?t*", "*L*o*n*g*", "*[a-l]*",
};

static void one(const char *mask)
{
    char pat[MAX_PATH], hit[100];
    WIN32_FIND_DATAA fd;
    int n = 0;

    lstrcpyA(pat, DIR "\\");
    pat[0] = drive;
    lstrcatA(pat, mask);
    CLR;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        say("API masks [%s]: none %s", mask, err());
        return;
    }
    do {
        unsigned i = 0;
        while (i < NAMES && lstrcmpiA(names[i], fd.cFileName))
            i++;
        hit[n++] = i < NAMES ? (char)('a' + i) : !lstrcmpA(fd.cFileName, ".") ? '.' : !lstrcmpA(fd.cFileName, "..") ? ':' : '!';
    } while (n < 99 && FindNextFileA(h, &fd));
    hit[n] = 0;
    const char *e = err();
    say("API masks [%s]: %s, then %s", mask, hit, e);
    FindClose(h);
}

void masks_group(void)
{
    char n[MAX_PATH];

    if (!CreateDirectoryA(path_on(DIR), 0))
        say("API masks no directory");
    for (unsigned i = 0; i < NAMES; i++) {
        wsprintfA(n, DIR "\\%s", names[i]);
        n[0] = drive;
        HANDLE h = CreateFileA(n, GENERIC_WRITE, 0, 0, CREATE_NEW, 0, 0);
        if (h == INVALID_HANDLE_VALUE)
            say("API masks no file [%s]: %s", names[i], err());
        else
            CloseHandle(h);
    }
    for (unsigned i = 0; i < sizeof masks / sizeof masks[0]; i++)
        one(masks[i]);
    for (unsigned i = 0; i < NAMES; i++) {
        wsprintfA(n, DIR "\\%s", names[i]);
        n[0] = drive;
        DeleteFileA(n);
    }
    RemoveDirectoryA(path_on(DIR));
}
