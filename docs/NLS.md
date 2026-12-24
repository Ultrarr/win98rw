# Cyrillic and the Russian user interface

How win98rw handles languages: code pages, locales, fonts, keyboard
layouts and translations of the programs.

## Code pages and locale

`w32/kernel32/nls.c`. The tables are made by `tools/mkcp.py` at build
time (from the open Unicode tables that ship with Python).

- ANSI: 1250, 1251, 1252; OEM: 437, 850, 866; UTF-8 (65001).
- `MultiByteToWideChar`, `WideCharToMultiByte` (with best-fit
  replacement: « » to ", — to -; flags `MB_USEGLYPHCHARS`,
  `WC_NO_BEST_FIT_CHARS`), `GetCPInfo`, `IsValidCodePage`. Both ways take one look-up a
  character: `mkcp.py` puts the best fits into the table to bytes, where a byte 20h–7Eh for a
  character from 80h up is always a best fit ([speed](BENCH.md#speed-of-text-calls)).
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
- Locales 0409h and 0419h support `GetLocaleInfoA`, `GetDateFormatA`
  (the Russian month name takes the genitive after the day number),
  `GetTimeFormatA`, `CompareStringA/W` (Cyrillic Yo, U+0401, sorts after
  E, U+0415; strings differ first by letter, then by accent, then by
  case, and hyphens and apostrophes only decide between strings that
  are otherwise equal, as on Windows 98 SE), `LCMapStringA/W`,
  `GetStringTypeA/W`, `lstrcmpA/W`, `lstrcmpiA/W`, `GetUserDefaultLangID` and friends.
  `lstrcmp` is `CompareString`'s word sort, so "abc" comes before "ABC";
  the `SETUPAPI.DLL` an installer brings along finds its sections by that
  order (NLSTEST 76).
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
  test disks and the system disk (`system.img`) have all four. A name without a path is looked up next to
  GDI32.DLL, in the Windows directory, in its `FONTS` and in the system
  directory. `AddFontResourceA` adds files.
- Font matching in `CreateFont`: character set (OEM or not), face name
  (and the usual Windows names: System, Fixedsys, Courier, Terminal, Small
  Fonts), height (positive or negative, as in Windows), width, weight, pitch.
  A font too small is enlarged by whole steps, and bold and italic are
  made from the regular face if there is no such one, as on Windows 98 SE
  ([rules](cleanroom/raster-fonts.md)). Each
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

### TrueType

`w32/gdi32/ttf.c` and `W98TTF.DLL` (`w32/w98ttf/`). GDI32 reads the names
and metrics of `.TTF` and `.TTC` files itself; the glyphs come from
`W98TTF.DLL`, which is FreeType 2.14.3 (its TrueType driver, the SFNT
tables and the monochrome rasterizer only, 103 KiB) with our glue. GDI32
loads it only when the first TrueType glyph is made, so with `TRUETYPE`
off and no program drawing TrueType text it is not in memory at all
(about 240 KB less at the desktop); it lives in the shared arena below
GDI32 (0BF000000h), one copy for all processes.

- Fonts come from the key Windows 98 keeps them in,
  `HKLM\Software\Microsoft\Windows\CurrentVersion\Fonts` (a name
  without a path is in `%windir%\FONTS`); if it names none, every `.TTF`
  in that folder; and from `AddFontResourceA` (`RemoveFontResourceA`
  takes them away).
- The system disk has the **Liberation Fonts** 2.1.5 (SIL OFL 1.1,
  unchanged, with their licence as `FONTS\LIBERATN.TXT`): Sans, Serif and
  Mono, each regular, bold, italic and bold italic, Latin, Greek and
  Cyrillic. `scripts/ttfonts.sh` fetches them; `fonts/TTFONTS.INF` puts
  them in the Fonts key. They have the widths of Arial, Times New Roman
  and Courier New, and GDI32 gives them for those names and for Helvetica,
  Tahoma, Verdana, Times, Georgia and Lucida Console; a name nobody has
  gets the family of its pitch and family bits.
- Text is drawn as Windows 98 draws TrueType without "smooth edges":
  hinted by the TrueType bytecode interpreter, one bit per pixel, no
  anti-aliasing. A size's glyphs are made the first time a string needs
  them and kept in the raster font layout, so drawing them costs what a
  `.FON` glyph costs. All sizes together keep at most 1/128 of the memory
  in glyphs (96 to 512 KiB, 160 KiB on a 20 MiB machine); past it the
  sizes used longest ago are dropped and made again when needed. Characters above
  255 pixels are [drawn from the outline](cleanroom/large-text.md#how-win98rw-draws-it) and mostly not kept.
- `W98TTF.DLL` reads a font in blocks of 8 KiB into the disk cache, since the
  glyphs of one text lie all over the file. When the program's own code draws or
  measures text, the blocks are read before the call begins, and others run
  meanwhile ([disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)).
- Matching: the height as in Windows (negative: the em; positive: the
  cell, `usWinAscent + usWinDescent`), the weight and italic pick a file
  of the family; bold or italic that the family has no file for is made
  up (strokes one pixel wider, or slanted). The character set picks the
  code page: `RUSSIAN_CHARSET` 1251, `EASTEUROPE_CHARSET` 1250,
  `ANSI_CHARSET` and `DEFAULT_CHARSET` the system's ANSI code page (as the
  `[FontSubstitutes]` of a Russian Windows 98 make it: our choice for every
  language), `SYMBOL_CHARSET` the symbol code points (F000h + byte).
- Arial, Helvetica, Times New Roman, Times and Courier New get the
  ascent, descent, average and maximum width Windows 98 SE reports for
  its own fonts at each size (`w32/gdi32/ttsizes.inc`, measured with
  `GetTextMetrics` for 4 to 255 pixels an em, regular and bold; the italics
  use the same numbers, [above 255 they grow evenly](cleanroom/large-text.md#truetype-fonts)). The Liberation fonts
  have the same widths of characters, but cells up to 3 pixels lower, and
  programs lay out their windows by them. A cell height picks the smallest
  size with just that height, or else the largest that is lower (TTTEST 40).
  Other fonts, and all at an angle, grow evenly: the size nearest to the height, or the next one that is not higher.
- `lfWidth` other than 0 (its sign does not count) is the average width, and the glyphs are stretched or
  squeezed to it as on Windows 98 SE: with p the pixels an em and a the average width at that size in whole pixels,
  they are hinted for ⌊p·f⌋ pixels an em across, f = width/a rounded to 1/256. The widths of 1677 stretched fonts
  measured on SE are all the same here. SE's cells
  are often a pixel lower for a stretched font, ours stay as without a width. The system's faces below, which
  are raster fonts on Windows, ignore it (SE repeats their pixels a whole number of times). TTTEST 61.
- `lfEscapement` turns the text ([rules](cleanroom/rotated-text.md)). The bitmaps of turned
  characters are kept like the others, in rows. What stands in for a raster font (MS Sans Serif, System)
  stays upright, as that font does on Windows.
- `GetTextMetrics` (`TMPF_TRUETYPE | TMPF_VECTOR`), `GetCharWidth`,
  `GetCharABCWidths` (the real A and C), `GetTextExtentPoint32`,
  `GetGlyphOutline` (`GGO_METRICS`, `GGO_BITMAP`, `GGO_NATIVE`,
  `GGO_BEZIER`, [the points and the matrix as on Windows](cleanroom/glyph-outlines.md); the `GGO_GRAYn_BITMAP` formats give the same glyph with
  full levels only: our choice),
  `GetOutlineTextMetrics`, `GetFontData`, `GetRasterizerCaps`
  (`TT_AVAILABLE | TT_ENABLED`), `EnumFontFamilies(Ex)` and `EnumFonts`
  (`TRUETYPE_FONTTYPE`; `EnumFontFamiliesEx` lists each family once for
  each of Western, Central European and Cyrillic it covers).
  `GetKerningPairs` returns the pairs of the font's `kern` table (format 0,
  horizontal; Liberation Sans and Serif have one, Liberation Mono none)
  between characters of the font's character set, scaled to its size;
  text output does not apply them, as in Windows 98.
- A glyph may reach past its advance (italics); one that starts left of
  its origin is cut there.

**System text.** With `W98RW_TRUETYPE` on (the default) the system's own
faces are TrueType too: System, MS Sans Serif, MS Shell Dlg, Microsoft
Sans Serif, Helv and Courier become Liberation Sans or Mono, so menus,
captions, dialogs, the shell, the file manager and the control panel draw
with it (MS Sans Serif 8 is Liberation Sans at 11 pixels a em, a 13-pixel
cell, as in Windows 98). Off, they stay the W98RW raster fonts above;
`Arial` and the other TrueType names still get TrueType. Terminal and
Fixedsys (the DOS window) and Small Fonts stay raster either way.
System has one size on Windows, 16 pixels high and bold, and only its
multiples, with an internal leading of 3; ours has the same heights, TrueType or
raster (TTTEST check 60). Delphi
lays out its forms by that height.

The switch is "TrueType system text" on the Control Panel's **win98rw
Settings** page: the value `TRUETYPE` ("1" or "0") of
`HKLM\Software\win98rw\Settings`, or `SET W98RW_TRUETYPE=0`, which wins
([SETTINGS.md](SETTINGS.md)). It takes effect at the next start of
win98rw: the stock fonts are made once. Without `W98TTF.DLL` or without TrueType fonts
everything is raster, as before (the test disks keep them in `C:\TT` for
TTTEST only).

**Cost** (`make bench`, 486 with 20 MB, against the raster fonts): memory
used at the desktop +390 KB (the DLL, the fonts' tables and the glyphs of
the system sizes), boot +10 %, creating and painting a window +8 %, the
start of FM.EXE +8 %; on the Pentium III the times are within 9 %.
With the switch off GDI32 still loads the DLL to know the fonts (about
300 KB). TTTEST prints the memory after each stage.

## Keyboard layout

`w32/user32/kbd.c`. Keys come from the kernel's queue of scan codes
(`w32/user32/keys.c`) or [from a program](testing/win32.md#keys-that-a-program-presses).
Each layout has a table of what a virtual key types with Shift, Ctrl and
Alt, as measured on Windows 98 SE: US, and JCUKEN in code page 1251. The
virtual key codes are the same in both, as in Windows.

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
  `GetKeyboardLayoutNameA`; `VkKeyScanA`, `MapVirtualKeyA` and `ToAscii`
  answer for the active layout;
  Alt+letter uses the active layout for menu mnemonics. For example,
  the A key (scan code 1Eh) selects a Russian File menu whose mnemonic
  is Cyrillic Ef (U+0424).
- The right Alt key is AltGr (Ctrl and Alt) in the Russian layout and types
  the Latin signs that have no key there: `@ $ ^ & [ ] { } < >`.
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

`TTTEST.EXE` (`tests/tttest.c`): on `test.img` it adds the Liberation
fonts from `C:\TT` with `AddFontResource`, on the system disk it finds
them in the system; it checks the mapping of Arial, Times New Roman,
Courier New and MS Sans Serif, the metrics, Latin and Cyrillic text drawn
into a DIB, bold, italic, 100 pixels, the outline calls, the enumeration,
and with `/OFF` that the system's faces stay raster. It prints the time
and the memory the glyphs took.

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
