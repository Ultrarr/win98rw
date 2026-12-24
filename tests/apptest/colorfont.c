/* APPTEST, checks 77-79: ChooseColor and ChooseFont of COMDLG32 with a
 * program's hook procedure and template.
 * Expected values are those of Windows 98 SE (docs/cleanroom/color-font-dialogs.md).
 * The hook works the dialogs with messages and closes them at once.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <cderr.h>
#include <dlgs.h>
#include <colordlg.h>
#include <string.h>
#include "filedlg.h"

#define OWN_BUTTON 500                  /* in both templates */
#define COLOR_TEMPLATE 203
#define FONT_TEMPLATE 204
#define WM_WORK (WM_APP + 1)
#define DATA 0x1234

enum work { COLOR_WORK, COLOR_LEAVE, FONT_WORK, FONT_EMPTY };

static CHOOSECOLORA cc;
static CHOOSEFONTA cf;
static LOGFONTA lf;
static COLORREF custom[16];
static HWND owner;
static UINT colorok, setrgb, helpmsg;
static enum work work;
static int check, veto, nok, nhelp, nmeasure, ninit, copy, own_control;
static char face[LF_FACESIZE];
static int kind;                        /* of the font chosen: TRUETYPE_FONTTYPE or RASTER_FONTTYPE */
static struct file_dialog_failure bad;

#define T(cond, what, value) \
    do { if (!(cond) && !bad.check) bad.check = check, bad.name = (what), bad.got = (long)(value); } while (0)

static LRESULT send(HWND d, int id, UINT m, WPARAM w, LPARAM l) { return SendDlgItemMessageA(d, id, m, w, l); }
static void press(HWND d, int id) { SendMessageA(d, WM_COMMAND, (WPARAM)id, (LPARAM)GetDlgItem(d, id)); }
static int number(HWND d, int id) { return (int)GetDlgItemInt(d, id, NULL, FALSE); }

static COLORREF fields(HWND d)
{
    return RGB(number(d, COLOR_RED), number(d, COLOR_GREEN), number(d, COLOR_BLUE));
}

static void pick(HWND d, int id, int i)
{
    send(d, id, CB_SETCURSEL, (WPARAM)i, 0);
    SendMessageA(d, WM_COMMAND, MAKEWPARAM(id, CBN_SELCHANGE), (LPARAM)GetDlgItem(d, id));
}

/* the colour dialog, whole: COLOR_SAT is not in the template */
static void work_color(HWND d)
{
    T(fields(d) == RGB(200, 100, 50), "the colour it begins with", fields(d));
    SendMessageA(d, setrgb, 0, RGB(255, 0, 0));
    T(fields(d) == RGB(255, 0, 0) && number(d, COLOR_HUE) == 0 && number(d, COLOR_LUM) == 120, "SETRGBSTRING", fields(d));
    SetDlgItemInt(d, COLOR_GREEN, 300, FALSE);
    T(number(d, COLOR_GREEN) == 255 && number(d, COLOR_HUE) == 40, "a value too large", number(d, COLOR_GREEN));
    SetDlgItemInt(d, COLOR_HUE, 160, FALSE);
    T(fields(d) == RGB(0, 0, 255), "the hue changes the colour", fields(d));
    press(d, COLOR_ADD);
    T(custom[0] == RGB(1, 1, 1), "custom colours are not the program's before OK", custom[0]);
    press(d, pshHelp);
    T(nhelp == 1, "the help message", nhelp);
    veto = 1;
    press(d, IDOK);
    T(nok == 1 && custom[0] == RGB(0, 0, 255), "COLOROKSTRING refused", nok);
    veto = 0;
    SendMessageA(d, setrgb, 0, RGB(1, 2, 3));
    press(d, IDOK);
    T(nok == 2, "COLOROKSTRING", nok);
}

/* the font dialog: there is no list of colours in the template */
static void work_font(HWND d)
{
    LOGFONTA l;
    int n = (int)send(d, cmb1, CB_GETCOUNT, 0, 0), i = 0;
    T(send(d, cmb1, CB_GETCURSEL, 0, 0) == CB_ERR && send(d, cmb2, CB_GETCURSEL, 0, 0) == 0 &&
      number(d, cmb3) == 10, "no face, the first style and 10 points", number(d, cmb3));
    T(SendMessageA(d, WM_CHOOSEFONT_GETLOGFONT, 0, (LPARAM)&l) == 1, "WM_CHOOSEFONT_GETLOGFONT without a face", 0);
    while (i < n && !(send(d, cmb1, CB_GETITEMDATA, (WPARAM)i, 0) & TRUETYPE_FONTTYPE))
        i++;
    kind = i < n ? TRUETYPE_FONTTYPE : RASTER_FONTTYPE;
    if (i == n)                         /* a disk without TrueType fonts */
        i = 0;
    T(n > 0, "the fonts", n);
    pick(d, cmb1, i);
    send(d, cmb1, CB_GETLBTEXT, (WPARAM)i, (LPARAM)face);
    T(send(d, cmb2, CB_GETCOUNT, 0, 0) == 4, "four styles", send(d, cmb2, CB_GETCOUNT, 0, 0));
    T(HIWORD(send(d, cmb2, CB_GETITEMDATA, 0, 0)) == (REGULAR_FONTTYPE | SCREEN_FONTTYPE | kind), "the type of a style",
      send(d, cmb2, CB_GETITEMDATA, 0, 0));
    pick(d, cmb2, 2);                   /* bold */
    if (kind == TRUETYPE_FONTTYPE) {
        T(send(d, cmb3, CB_GETITEMDATA, 10, 0) == 24, "the sizes", send(d, cmb3, CB_GETITEMDATA, 10, 0));
        pick(d, cmb3, 10);
    } else {                            /* it has only its own sizes, another is typed */
        SetDlgItemTextA(d, cmb3, "24");
        SendMessageA(d, WM_COMMAND, MAKEWPARAM(cmb3, CBN_EDITCHANGE), (LPARAM)GetDlgItem(d, cmb3));
    }
    CheckDlgButton(d, chx2, BST_CHECKED);
    press(d, chx2);
    memset(&l, 0, sizeof l);
    T(!SendMessageA(d, WM_CHOOSEFONT_GETLOGFONT, 0, (LPARAM)&l) && l.lfHeight == -MulDiv(24, cf.iPointSize, 72) &&
      l.lfWeight == FW_BOLD && l.lfUnderline && !l.lfItalic && !strcmp(l.lfFaceName, face), "WM_CHOOSEFONT_GETLOGFONT", l.lfHeight);
    press(d, psh3);
    T(IsWindow(d) && lf.lfHeight == 0, "Apply is for the hook", lf.lfHeight);
    press(d, pshHelp);
    T(nhelp == 1, "the help message", nhelp);
    press(d, IDOK);
}

static UINT_PTR CALLBACK hook(HWND d, UINT m, WPARAM w, LPARAM l)
{
    int color = work == COLOR_WORK || work == COLOR_LEAVE;
    if (m == WM_MEASUREITEM && !ninit)
        nmeasure++;
    if (m == WM_INITDIALOG) {
        ninit++;
        /* a copy of the program's structure, and the dialog is filled */
        copy = color ? l != (LPARAM)&cc && ((CHOOSECOLORA *)l)->lCustData == DATA :
                       l != (LPARAM)&cf && ((CHOOSEFONTA *)l)->lCustData == DATA && send(d, cmb1, CB_GETCOUNT, 0, 0) > 0;
        own_control = GetDlgItem(d, OWN_BUTTON) != NULL;
        PostMessageA(d, WM_WORK, 0, 0);
        return 1;
    }
    if (m == WM_WORK) {
        if (work == COLOR_WORK)
            work_color(d);
        else if (work == FONT_WORK)
            work_font(d);
        else if (work == FONT_EMPTY)
            press(d, IDOK);
        else
            EndDialog(d, 7);
        if (bad.check)
            EndDialog(d, 0);
        return 1;
    }
    if (m == colorok && m) {
        nok++;
        return (UINT_PTR)veto;
    }
    return 0;
}

static LRESULT CALLBACK owner_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == helpmsg && m)
        nhelp += (work == COLOR_WORK ? ((CHOOSECOLORA *)l)->lCustData : ((CHOOSEFONTA *)l)->lCustData) == DATA;
    return DefWindowProcA(h, m, w, l);
}

/* nothing may wait for a person */
static void CALLBACK too_long(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    HWND d = GetLastActivePopup(owner);
    T(0, "the dialog did not close", ninit);
    if (d && d != owner)
        EndDialog(d, 0);
}

static BOOL show(enum work what, DWORD flags, int tpl)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    BOOL r;
    work = what;
    veto = nok = nhelp = nmeasure = ninit = copy = own_control = 0;
    UINT_PTR t = SetTimer(NULL, 0, 15000, too_long);
    if (what == COLOR_WORK || what == COLOR_LEAVE) {
        memset(&cc, 0, sizeof cc);
        for (int i = 0; i < 16; i++)
            custom[i] = RGB(1, 1, 1);
        cc.lStructSize = sizeof cc;
        cc.hwndOwner = owner;
        cc.hInstance = (HWND)inst;
        cc.rgbResult = RGB(200, 100, 50);
        cc.lpCustColors = custom;
        cc.Flags = flags | CC_ENABLEHOOK;
        cc.lCustData = DATA;
        cc.lpfnHook = hook;
        cc.lpTemplateName = MAKEINTRESOURCEA(tpl);
        r = ChooseColorA(&cc);
    } else {
        HDC dc = GetDC(NULL);
        memset(&cf, 0, sizeof cf);
        memset(&lf, 0, sizeof lf);
        cf.lStructSize = sizeof cf;
        cf.hwndOwner = owner;
        cf.hInstance = inst;
        cf.lpLogFont = &lf;
        cf.iPointSize = GetDeviceCaps(dc, LOGPIXELSY);  /* not read by the dialog, but by the check */
        cf.Flags = flags | CF_ENABLEHOOK | CF_SCREENFONTS;
        cf.lCustData = DATA;
        cf.lpfnHook = hook;
        cf.lpTemplateName = MAKEINTRESOURCEA(tpl);
        ReleaseDC(NULL, dc);
        r = ChooseFontA(&cf);
    }
    KillTimer(NULL, t);
    T(ninit == 1 && copy, "WM_INITDIALOG with a copy of the structure", ninit);
    T(own_control == (tpl != 0), "the program's own control", own_control);
    return r;
}

static DWORD color_error(DWORD size, DWORD flags, int tpl)
{
    memset(&cc, 0, sizeof cc);
    cc.lStructSize = size;
    cc.hInstance = (HWND)GetModuleHandleA(NULL);
    cc.lpCustColors = custom;
    cc.Flags = flags;
    cc.lpTemplateName = MAKEINTRESOURCEA(tpl);
    return ChooseColorA(&cc) ? 0 : CommDlgExtendedError();
}

static DWORD font_error(DWORD size, DWORD flags, int tpl)
{
    memset(&cf, 0, sizeof cf);
    cf.lStructSize = size;
    cf.hInstance = GetModuleHandleA(NULL);
    cf.lpLogFont = &lf;
    cf.nSizeMin = 20;
    cf.nSizeMax = 10;
    cf.Flags = flags | CF_SCREENFONTS;
    cf.lpTemplateName = MAKEINTRESOURCEA(tpl);
    return ChooseFontA(&cf) ? 0 : CommDlgExtendedError();
}

const struct file_dialog_failure *color_font_dialogs(void)
{
    WNDCLASSA wc;
    DWORD e;
    BOOL r;
    colorok = RegisterWindowMessageA(COLOROKSTRINGA);
    setrgb = RegisterWindowMessageA(SETRGBSTRINGA);
    helpmsg = RegisterWindowMessageA(HELPMSGSTRINGA);
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = owner_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "AppColorFont";
    RegisterClassA(&wc);
    owner = CreateWindowExA(0, "AppColorFont", "Colours and fonts", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, wc.hInstance, NULL);

    check = 77;
    T((e = color_error(sizeof cc + 4, 0, 0)) == CDERR_STRUCTSIZE, "ChooseColor: the size of the structure", e);
    T((e = color_error(sizeof cc, CC_ENABLETEMPLATE, 0)) == CDERR_NOTEMPLATE, "ChooseColor: no template name", e);
    T((e = color_error(sizeof cc, CC_ENABLETEMPLATE, 999)) == CDERR_FINDRESFAILURE, "ChooseColor: no such template", e);
    T((e = color_error(sizeof cc, CC_ENABLEHOOK, 0)) == CDERR_NOHOOK, "ChooseColor: no hook procedure", e);
    r = show(COLOR_WORK, CC_ENABLETEMPLATE | CC_FULLOPEN | CC_RGBINIT | CC_SHOWHELP, COLOR_TEMPLATE);
    T(r && cc.rgbResult == RGB(1, 2, 3), "ChooseColor: the colour returned", cc.rgbResult);
    r = show(COLOR_LEAVE, 0, 0);
    T(r == 7, "ChooseColor: what the hook gave EndDialog", r);

    check = 78;
    T((e = font_error(sizeof cf + 4, 0, 0)) == CDERR_STRUCTSIZE, "ChooseFont: the size of the structure", e);
    T((e = font_error(sizeof cf, CF_ENABLETEMPLATE, 0)) == CDERR_FINDRESFAILURE, "ChooseFont: no template name", e);
    T((e = font_error(sizeof cf, CF_ENABLETEMPLATE, 999)) == CDERR_FINDRESFAILURE, "ChooseFont: no such template", e);
    T((e = font_error(sizeof cf, CF_ENABLEHOOK, 0)) == CDERR_NOHOOK, "ChooseFont: no hook procedure", e);
    T((e = font_error(sizeof cf, CF_LIMITSIZE, 0)) == CFERR_MAXLESSTHANMIN, "ChooseFont: limits the wrong way round", e);
    r = show(FONT_WORK, CF_ENABLETEMPLATE | CF_EFFECTS | CF_APPLY | CF_SHOWHELP, FONT_TEMPLATE);
    T(r && cf.iPointSize == 240 && (cf.nFontType & ~SIMULATED_FONTTYPE) == (BOLD_FONTTYPE | SCREEN_FONTTYPE | kind), "ChooseFont: size and type", cf.nFontType);
    T(!strcmp(lf.lfFaceName, face) && lf.lfWeight == FW_BOLD && lf.lfUnderline && !lf.lfWidth, "ChooseFont: the font returned", lf.lfWeight);
    T(nmeasure > 0, "ChooseFont: the hook sees messages before WM_INITDIALOG", nmeasure);

    check = 79;
    r = show(FONT_EMPTY, 0, 0);
    T(r && (cf.Flags & (CF_NOFACESEL | CF_NOSTYLESEL | CF_NOSIZESEL)) == CF_NOFACESEL, "ChooseFont: OK without a face", cf.Flags);
    T(!lf.lfFaceName[0] && lf.lfHeight < 0 && cf.iPointSize == 100, "ChooseFont: the font without a face", cf.iPointSize);

    DestroyWindow(owner);
    return bad.check ? &bad : NULL;
}
