# Cyrillic and the Russian user interface

How win98rw handles languages: code pages, locales, fonts, keyboard
layouts and translations of the programs.

## Code pages and locale

`w32/kernel32/nls.c`. The tables are made by `tools/mkcp.py` at build
time (from the open Unicode tables that ship with Python).

- ANSI: 1250, 1251, 1252; OEM: 437, 850, 866; UTF-8 (65001).
- `MultiByteToWideChar`, `WideCharToMultiByte` (with best-fit
  replacement: « » to ", — to -; flags `MB_USEGLYPHCHARS`,
  `WC_NO_BEST_FIT_CHARS`), `GetCPInfo`, `IsValidCodePage`.
- The system code pages and locale are read from where Windows 98 keeps
  them:

  ```
  [HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\Nls\CodePage]
  "ACP"="1251"
  "OEMCP"="866"

  [HKEY_CURRENT_USER\Control Panel\International]
  "Locale"="00000419"
  ```

  Without these keys the system is US English (1252/437, 0409h). The test
  registry (`tests/registry/base.reg`) is Russian.
- Locales 0409h and 0419h: `GetLocaleInfoA`, `GetDateFormatA` (genitive
  month name after the day number: «30 ноября 2026 г.»),
  `GetTimeFormatA`, `CompareStringA/W` (Ё after Е), `LCMapStringA/W`,
  `GetStringTypeA/W`, `lstrcmpiA/W`, `GetUserDefaultLangID` and friends.
- `FindResource` picks the resource in the user's language, then the same
  primary language, neutral, English.
- USER32: `CharUpper`, `CharLower`, `IsCharAlpha` use the tables of the
  ANSI code page (`W98RW_NlsTables` from KERNEL32); `CharToOem`/`OemToChar`
  convert 1251 ↔ 866.

## Fonts

`w32/gdi32/font.c`. GDI32 reads Windows bitmap fonts: `.FON` files (an NE
module with FONT resources in the Windows 3.0 format, versions 2.0 and
3.0; the format is described in the Windows SDK).

- At startup it loads the files named in SYSTEM.INI `[boot]` `fonts.fon`,
  `fixedfon.fon`, `oemfonts.fon`; if there are none, our own
  `SYS<ANSI>.FON` and `OEM<OEM>.FON` (for example `SYS1251.FON`,
  `OEM866.FON`); if those are missing, 1252/437, then 1251/866. The
  `interactive.img` floppy (Russian registry) carries only 1251 and 866;
  the system disk (`system.img`) has all four. A name without a path is looked up next to
  GDI32.DLL, in the Windows directory, in its `FONTS` and in the system
  directory. `AddFontResourceA` adds files.
- Font matching in `CreateFont`: character set (OEM or not), face name
  (and the usual Windows names: System, Fixedsys, Courier, Terminal, Small
  Fonts), height (positive or negative, as in Windows), weight, pitch.
  Bold is synthesised from the regular face if there is no bold one. Each
  character has its own width (proportional fonts work too).
- If there are no font files at all, the BIOS 8x16 and 8x8 fonts remain,
  as before.
- `ExtTextOutW`, `TextOutW`, `GetTextExtentPoint32W` exist (through ANSI,
  as in Windows 98).

Our fonts are built by `tools/mkfon.py` from the **Terminus Font**
(`fonts/*.bdf`, SIL OFL 1.1 license, see
[../fonts/README.md](../fonts/README.md)):

| Face | Size | Where it is used |
|---|---|---|
| W98RW System | 8x16, bold | `SYSTEM_FONT`: captions, buttons, menus |
| W98RW Fixed | 8x16 | `ANSI_FIXED_FONT`, height 13 and more |
| W98RW Sans | 13 high, proportional | MS Sans Serif, MS Shell Dlg, Arial, Tahoma: `DEFAULT_GUI_FONT`, dialogs (DS_SETFONT), shell, FM |
| W98RW Small | 6x12 | Small Fonts |
| W98RW Terminal | 8x16 and 6x12, OEM | `OEM_FIXED_FONT`: DOS window |

We do not take Microsoft fonts (clean-room, [CLEANROOM.md](CLEANROOM.md)).
Users may put their own `.FON` files from their own copy of Windows and
name them in SYSTEM.INI.

## Keyboard layout

`w32/user32/kbd.c`. Keys come from the BIOS (which only knows US); while
the Russian layout is active, the characters of the keys come from the
ЙЦУКЕН table (code page 1251), and the virtual key codes stay the same, as
in Windows.

- Layouts and the switching hotkey are kept where Windows 98 keeps them:

  ```
  [HKEY_CURRENT_USER\Keyboard Layout\Preload]
  "1"="00000409"
  "2"="00000419"

  [HKEY_CURRENT_USER\Keyboard Layout\Toggle]
  "Hotkey"="1"        ; 1 Alt+Shift, 2 Ctrl+Shift, 3 none
  ```

  Without them: English, plus Russian if the ANSI code page is 1251.
- The switch happens when the hotkey's keys are released and nothing else
  was pressed in between. There is one layout for all programs. The window
  with the focus gets `WM_INPUTLANGCHANGE`, the shell gets
  `HSHELL_LANGUAGE`.
- `GetKeyboardLayout`, `GetKeyboardLayoutList`, `ActivateKeyboardLayout`
  (including `HKL_NEXT`/`HKL_PREV`), `LoadKeyboardLayoutA`,
  `GetKeyboardLayoutNameA`; `VkKeyScanA` knows the Russian letters;
  Alt+letter gives the letter of the active layout (for mnemonics such as
  «&Файл»).
- SHELL shows En/Ru next to the clock; a click switches.

## USER32's own words

`w32/user32/lang.c`: the MessageBox buttons (OK, Cancel, Yes, No, Abort,
Retry, Ignore), the "Error" caption and the window's system menu (Restore,
Move, Size, Minimize, Maximize, Close), in the user's language or the one
passed to `MessageBoxExA`.

## File names

Programs see file names in the ANSI code page (1251), while on the DOS
disk they are stored in OEM (866), as in Windows 98. KERNEL32 converts
names both ways: when opening, creating, searching (`FindFirstFileA`), in
`GetCurrentDirectoryA` and `GetFullPathNameA`. A character that does not
exist in OEM becomes "_". `SetFileApisToOEM` switches the process to OEM
names, `AreFileApisANSI` reports which is selected.

FreeDOS has its own upper-case table (cp437), so lower-case Russian
letters in file names may still get mangled; upper case is safer.
`COUNTRY=007,866` in FreeDOS will fix it.

## Programs in two languages

Strings, menus and dialogs are in the resources twice: `LANGUAGE 0x09,
0x01` and `LANGUAGE 0x19, 0x01` (the `.rc` files are UTF-8 with
`#pragma code_page(65001)`, windres converts them to Unicode), and
`FindResource` picks the user's language. USER32 converts menu and dialog
text from the template to the ANSI code page.

- SHELL (`shell/shell.rc`): the Start button, the Run window, the exit
  question. The Start menu items come from `SHELL.INI`: a `[Name.LLLL]`
  section (`[Programs.0419]`) replaces `[Name]` for users of that
  language. The file is in code page 1251.
- FM (`apps/fm/fm.rc`): menus, columns, questions, help; file dates in
  the locale's format.
- MS-DOS window (`apps/dosprmpt/dosprmpt.rc`): caption and menu.
- CONTROL (`tools/control/control.rc`): all pages. The command line stays
  English (`CONTROL display|sound|mouse|drivers|language`).
- REGEDIT (`w32/regedit/regedit.rc`): menus, dialogs, "(Default)". The
  command line and the text-mode messages are English.

## Choosing the language

The "Language and layout" page of the control panel (`CONTROL language`):

- user interface language: English or Russian (`Locale` = 00000409 or
  00000419);
- layout switching: Alt+Shift, Ctrl+Shift or none (`Toggle\Hotkey`);
- whether the Russian layout is installed (the `Preload` list).

If Russian is selected and the ANSI code page is not 1251, the page sets
ACP=1251 and OEMCP=866, otherwise Cyrillic would show as "?". The settings
apply to programs started after the change. The logic is in
`tools/control/settings.c`, the tests in `tests/host/cfgtest.c`.

## Testing

`NLSTEST.EXE` (`tests/nlstest.c`, in CI `W32RUN NLSTEST /T`): code pages
both ways, UTF-8, best-fit replacement, locale, dates, string comparison,
case and layouts in USER32, resources in two languages, fonts and drawing
a Cyrillic letter.

## Next

- DOS: a code page 866 font for the full-screen text mode and a keyboard
  driver for the DOS machines (FreeDOS DISPLAY and KEYB).
- FreeDOS `COUNTRY=007,866`: correct 866 upper-case letters in file
  names.
- DRVINST messages (driver installation errors) are still English only.
