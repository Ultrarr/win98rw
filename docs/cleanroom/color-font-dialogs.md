# Colour and font dialogs

What `ChooseColor` and `ChooseFont` do on Windows 98 SE for a program that brings a hook procedure or a template, and what
the dialogs answer in general. The rules come from the SDK's documentation (`dlgs.h`, `colordlg.h`) and from probes that work the
dialogs from their own hook and write down messages, fields, lists, pixels and results.
`w32/comdlg32/color.c` and `fontdlg.c` follow them; APPTEST checks 77 to 79
([colorfont.c](../../tests/apptest/colorfont.c)) keep them and pass on SE too.
The file dialogs have [their own page](file-dialogs.md).

## Both

- The hook works on a copy of the program's structure, which is in `lParam` of `WM_INITDIALOG`. It gets that message last, with the
  dialog filled, and every other message first; an answer other than 0 ends its handling.
- A template may move the controls, leave out any of them and add its own.
- Help sends `commdlg_help` to the owner, with the copy in `lParam`.
- What refuses the call at once, with 0 and `CommDlgExtendedError`:

| Case | `ChooseColor` | `ChooseFont` |
|---|---|---|
| no structure | `CDERR_INITIALIZATION` | `CDERR_INITIALIZATION` |
| another size of the structure, larger too | `CDERR_STRUCTSIZE` | `CDERR_STRUCTSIZE` |
| a template without a name | `CDERR_NOTEMPLATE` | `CDERR_FINDRESFAILURE` |
| a template that is not there | `CDERR_FINDRESFAILURE` | `CDERR_FINDRESFAILURE` |
| a template handle of 0 | `CDERR_INITIALIZATION` | `CDERR_INITIALIZATION` |
| a hook flag without a procedure | `CDERR_NOHOOK` | `CDERR_NOHOOK` |
| `nSizeMax` below `nSizeMin` with `CF_LIMITSIZE` | | `CFERR_MAXLESSTHANMIN` |
| neither `CF_SCREENFONTS` nor a printer, or no font passes the flags | | a message, then `CFERR_NOFONTS` |

## ChooseColor

- The result is what `EndDialog` got, so a hook that ends the dialog with 7 makes the function return 7.
- `rgbResult` comes back from the copy, after Cancel too; the flags do not.
- `COLOROKSTRING` comes at OK with the colour in the copy; an answer other than 0 keeps the dialog open.
- The program's 16 custom colours are written at OK, before `COLOROKSTRING`, and at Cancel, not at "Add to Custom Colors".
- `SETRGBSTRING` counts only once the right half is open.
- The dialog opens with its left half: its right edge is halfway between the right of `COLOR_BOX1` and the left of
  `COLOR_RAINBOW`, and the fields at the right are disabled and empty. `COLOR_MIX` or `CC_FULLOPEN` opens the whole and disables
  `COLOR_MIX`; `CC_PREVENTFULLOPEN` only disables it.
- `COLOR_BOX1` holds 8 by 6 boxes, 5 pixels apart and as large as fit; `COLOR_CUSTOM1` 8 by 2 of the same size. The box chosen has a
  black frame, the one with the focus a dotted one. Arrow keys stop at the edges, Space chooses. A double click does not
  close the dialog. Without a box of the colour given, the first one has the frame.
- "Add" fills the custom boxes by columns (1, 9, 2, 10 …); a click on a custom box makes it the next.
- Hue runs from 0 to 239, saturation and luminosity to 240, computed as in Microsoft's published example of the conversion. A value
  too large becomes the largest, an empty field gets its value back when it loses the focus. Each group of three fields
  refills the other.
- `COLOR_RAINBOW` shows hue and saturation at luminosity 120, `COLOR_LUMSCROLL` the luminosity, `COLOR_CURRENT` the colour and
  the nearest solid one. `COLOR_SOLID` (`Alt+O`, a button outside the window) takes the solid one. With `CC_SOLIDCOLOR` only solid ones
  are shown and returned.

## ChooseFont

- Only 1 from `EndDialog` is success; any other value returns 0.
- The hook sees messages before `WM_INITDIALOG` as well, `WM_MEASUREITEM` among them.
- Controls: `cmb1` the fonts, `cmb2` the styles, `cmb3` the sizes, `cmb4` the colours, `cmb5` the scripts, `chx1` struck out, `chx2`
  underlined, `stc5` the place of the sample, `stc6` a line about the font, `psh3` Apply, `pshHelp`. Without `CF_EFFECTS` the group
  `grp1`, `chx1`, `chx2`, `stc4` and `cmb4` are hidden; without `CF_APPLY` and `CF_SHOWHELP` the two buttons.
- The data of a line: in `cmb1` 2000h plus the kind of font (4 TrueType, 1 raster), in `cmb2` the font type in the high word, in `cmb3`
  the size, in `cmb4` the colour, in `cmb5` the character set.
- Styles are Regular, Italic, Bold and Bold Italic. Those a font lacks are made of its others, unless `CF_NOSIMULATIONS` is given. The
  style chosen from the list stays wanted: after a font that has only Bold the next one is regular again. A style typed is not kept.
- A raster font has its own sizes, others 8 to 12, 14 to 28 by two, 36, 48 and 72. `CF_LIMITSIZE` shortens the list.
- Without `CF_INITTOLOGFONTSTRUCT` no font is chosen, the style is the first and the size 10; `iPointSize` is not read.
- `CF_TTONLY`, `CF_SCALABLEONLY`, `CF_FIXEDPITCHONLY`, `CF_NOVECTORFONTS`, `CF_SCRIPTSONLY` (no OEM and symbol fonts) and `CF_SELECTSCRIPT`
  (only fonts with that character set) filter the fonts. `CF_NOSCRIPTSEL` leaves one disabled script and returns
  `DEFAULT_CHARSET`.
- A colour that is not in the list becomes black.
- `CF_USESTYLE` chooses the style by its name and gives the name back.
- Typing a name that exists, in any case, chooses it; the beginning of one brings its line to the top.
- `WM_CHOOSEFONT_GETLOGFONT` answers 0, or 1 while a font, a style or a size is missing. `WM_CHOOSEFONT_SETLOGFONT` changes only the
  style. `WM_CHOOSEFONT_SETFLAGS` stores the flags. Apply does nothing by itself: it is for the hook.
- OK with something missing succeeds: the flags get `CF_NOFACESEL`, `CF_NOSTYLESEL` or `CF_NOSIZESEL` and the `LOGFONT` holds only what is
  known. With `CF_FORCEFONTEXIST` a message comes instead and the dialog stays open, as for a size that is no number or
  outside the limits.
- The `LOGFONT` returned is the one the font was listed with, its height negative and its width and angle 0; `iPointSize` is
  ten times the size and `nFontType` the data of the style.

## What differs on win98rw

- There is no "?" button in the caption, and the texts are our own.
- A template without `COLOR_RAINBOW` keeps its width; SE cuts it in the middle of the boxes. SE hangs without `COLOR_BOX1`.
- Styles and colours have Russian names on a Russian system; `CF_USESTYLE` takes the English names there too.
- Cancel leaves the program's `LOGFONT` alone; SE writes into it once OK was refused.
- SE sets a flag of its own (20000000h) in `Flags`; it is not set here.
- The scripts are those GDI32 lists: Western, Central European and Cyrillic.
- 16-bit programs have no colour and font dialogs.
