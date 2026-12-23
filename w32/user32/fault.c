/* USER32.DLL for win98rw: the box that says a program has failed.
 *
 * KERNEL32 calls W98RW_UserFaultBox when an exception reaches no handler
 * (exc.c) and the program has USER32. Like Windows 98, it says that the
 * program performed an illegal operation and will be shut down, and
 * where: what went wrong, in which module, at which address. The words
 * are English or Russian, by the user's language. The program ends when
 * the box is closed. W98RW_UserDiscBox asks for a CD.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

enum { F_TEXT, F_PAGE, F_GP, F_DIV, F_ILL, F_STACK, F_OTHER, F_DISC, F_N };

static const char *const en[F_N] = {
    [F_TEXT] = "This program has performed an illegal operation\nand will be shut down.\n\n"
               "If the problem persists, contact the program vendor.",
    [F_PAGE] = "%s caused an invalid page fault in\nmodule %s at %04x:%08x.",
    [F_GP] = "%s caused a general protection fault in\nmodule %s at %04x:%08x.",
    [F_DIV] = "%s caused a divide error in\nmodule %s at %04x:%08x.",
    [F_ILL] = "%s caused an invalid instruction in\nmodule %s at %04x:%08x.",
    [F_STACK] = "%s caused a stack fault in\nmodule %s at %04x:%08x.",
    [F_OTHER] = "%s caused an exception %08X in\nmodule %s at %04x:%08x.",
    [F_DISC] = "Please insert the CD-ROM %s\n(serial number %04X-%04X) in drive %c:.\n\n"
               "If the CD-ROM is still in the drive, it may require cleaning.",
};
static const char *const ru_utf8[F_N] = {
    [F_TEXT] = "Программа выполнила недопустимую операцию\nи будет закрыта.\n\n"
               "Если ошибка будет повторяться, обратитесь\nк разработчику программы.",
    [F_PAGE] = "Программа %s вызвала ошибку страницы\nв модуле %s по адресу %04x:%08x.",
    [F_GP] = "Программа %s вызвала общую ошибку защиты\nв модуле %s по адресу %04x:%08x.",
    [F_DIV] = "Программа %s вызвала ошибку деления\nв модуле %s по адресу %04x:%08x.",
    [F_ILL] = "Программа %s выполнила недопустимую команду\nв модуле %s по адресу %04x:%08x.",
    [F_STACK] = "Программа %s вызвала ошибку стека\nв модуле %s по адресу %04x:%08x.",
    [F_OTHER] = "Программа %s вызвала исключение %08X\nв модуле %s по адресу %04x:%08x.",
    [F_DISC] = "Вставьте компакт-диск %s\n(серийный номер %04X-%04X) в дисковод %c:.\n\n"
               "Если диск уже в дисководе, возможно, его нужно протереть.",
};

/* string i in the user's language, in the ANSI code page */
static const char *word(int i, char *buf, int size)
{
    WORD lang = GetUserDefaultLangID();
    if (PRIMARYLANGID(lang) != LANG_RUSSIAN || GetACP() != 1251)
        return en[i];
    WCHAR w[256];
    int n = MultiByteToWideChar(CP_UTF8, 0, ru_utf8[i], -1, w, 256);
    if (n <= 0 || !WideCharToMultiByte(CP_ACP, 0, w, n, buf, size, NULL, NULL))
        return en[i];
    return buf;
}

/* exe and module: names; code and info: from the EXCEPTION_RECORD */
EXPORT void WINAPI W98RW_UserFaultBox(LPCSTR exe, LPCSTR module, DWORD code, DWORD info1, WORD cs, DWORD eip)
{
    int k;
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: k = info1 == 0xFFFFFFFF ? F_GP : F_PAGE; break;
    case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_INT_OVERFLOW: k = F_DIV; break;
    case EXCEPTION_ILLEGAL_INSTRUCTION: case EXCEPTION_PRIV_INSTRUCTION: k = F_ILL; break;
    case EXCEPTION_STACK_OVERFLOW: k = F_STACK; break;
    default: k = F_OTHER; break;
    }
    char tb[512], fb[256], detail[320], text[900];
    const char *f = word(k, fb, sizeof fb);
    if (k == F_OTHER)
        wsprintfA(detail, f, exe, (unsigned)code, module, cs, (unsigned)eip);
    else
        wsprintfA(detail, f, exe, module, cs, (unsigned)eip);
    wsprintfA(text, "%s\n\n%s", word(F_TEXT, tb, sizeof tb), detail);
    MessageBoxA(NULL, text, exe, MB_OK | MB_ICONHAND | MB_TOPMOST | MB_SETFOREGROUND);
}

/* A page of a running program is on a CD that is not in its drive (exc.c).
 * drive: 0 = A:. 1: look again, 0: cancelled */
EXPORT int WINAPI W98RW_UserDiscBox(DWORD drive, DWORD serial, LPCSTR label)
{
    char tb[256], text[320];
    wsprintfA(text, word(F_DISC, tb, sizeof tb), label, (unsigned)(serial >> 16), (unsigned)(serial & 0xFFFF),
              (char)('A' + drive));
    return MessageBoxA(NULL, text, NULL, MB_OKCANCEL | MB_ICONHAND | MB_TOPMOST | MB_SETFOREGROUND) == IDOK;
}
