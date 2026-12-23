/* USER32.DLL for win98rw: USER's own words (MessageBox buttons, the system
 * menu, the menu of an EDIT control) in English and Russian, by the user's language
 * (GetUserDefaultLangID, KERNEL32 nls.c) or the one a caller names. The
 * Russian ones are kept in UTF-8 here and turned into the ANSI code page
 * once.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

static const char *const en[UI_N] = {
    [UI_OK] = "OK", [UI_CANCEL] = "Cancel", [UI_ABORT] = "&Abort", [UI_RETRY] = "&Retry",
    [UI_IGNORE] = "&Ignore", [UI_CLOSE_BUTTON] = "&Close", [UI_YES] = "&Yes", [UI_NO] = "&No", [UI_ERROR] = "Error",
    [UI_RESTORE] = "&Restore", [UI_MOVE] = "&Move", [UI_SIZE] = "&Size", [UI_MINIMIZE] = "Mi&nimize",
    [UI_MAXIMIZE] = "Ma&ximize", [UI_CLOSE] = "&Close\tAlt+F4",
    [UI_UNDO] = "&Undo", [UI_CUT] = "Cu&t", [UI_COPY] = "&Copy", [UI_PASTE] = "&Paste",
    [UI_DELETE] = "&Delete", [UI_SELECT_ALL] = "Select &All",
    [UI_MORE_WINDOWS] = "&More Windows...", [UI_SELECT_WINDOW] = "Select Window",
};
static const char *const ru_utf8[UI_N] = {
    [UI_OK] = "OK", [UI_CANCEL] = "Отмена", [UI_ABORT] = "&Прервать", [UI_RETRY] = "&Повторить",
    [UI_IGNORE] = "П&ропустить", [UI_CLOSE_BUTTON] = "&Закрыть", [UI_YES] = "&Да", [UI_NO] = "&Нет", [UI_ERROR] = "Ошибка",
    [UI_RESTORE] = "&Восстановить", [UI_MOVE] = "&Переместить", [UI_SIZE] = "Ра&змер",
    [UI_MINIMIZE] = "&Свернуть", [UI_MAXIMIZE] = "Р&азвернуть", [UI_CLOSE] = "&Закрыть\tAlt+F4",
    [UI_UNDO] = "&Отменить", [UI_CUT] = "&Вырезать", [UI_COPY] = "&Копировать", [UI_PASTE] = "Вст&авить",
    [UI_DELETE] = "&Удалить", [UI_SELECT_ALL] = "Выделить в&се",
    [UI_MORE_WINDOWS] = "Др&угие окна...", [UI_SELECT_WINDOW] = "Выбор окна",
};

const char *ui_text(int id, WORD lang)
{
    static char ru[UI_N][32];
    static int ready;
    if (id < 0 || id >= UI_N)
        return "";
    if (!lang)
        lang = GetUserDefaultLangID();
    if (PRIMARYLANGID(lang) != LANG_RUSSIAN || GetACP() != 1251)
        return en[id];
    if (!ready) {
        ready = 1;
        for (int i = 0; i < UI_N; i++) {
            WCHAR w[32];
            int n = MultiByteToWideChar(CP_UTF8, 0, ru_utf8[i], -1, w, 32);
            if (n <= 0 || !WideCharToMultiByte(CP_ACP, 0, w, n, ru[i], sizeof ru[i], NULL, NULL))
                strncpy_(ru[i], en[i], sizeof ru[i]);
        }
    }
    return ru[id];
}
