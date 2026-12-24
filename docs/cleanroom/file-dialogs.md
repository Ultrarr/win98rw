# Open and Save As dialogs

What `GetOpenFileName` and `GetSaveFileName` do on Windows 98 SE for a program that brings a hook procedure or a template.
The rules come from the SDK's documentation and from a probe that works the dialogs from its own hook and writes down
messages, lists and results. `w32/comdlg32/filedlg.c` and `olddlg.c` follow them; APPTEST checks 70 to 76
([filedlg.c](../../tests/apptest/filedlg.c)) keep them and pass on SE too.

## Which dialog

| Flags | Dialog |
|---|---|
| `OFN_EXPLORER` | the Explorer style |
| none of the next row | the Explorer style |
| `OFN_ENABLEHOOK`, `OFN_ENABLETEMPLATE`, `OFN_ENABLETEMPLATEHANDLE` or `OFN_ALLOWMULTISELECT` without `OFN_EXPLORER` | the style of Windows 3.1 |

InstallShield 3 and 5 choose the folder of a program ("Browse") with the second one: a Save As dialog with a hook and a
template that shows only the folders and the drives, and an edit field of its own.

Refused at once, with 0 and `CommDlgExtendedError`: a template without a name (`CDERR_NOTEMPLATE`), one that is not there
(`CDERR_FINDRESFAILURE`), a template handle of 0 (`CDERR_LOADRESFAILURE`), and in the old style a hook flag without a
procedure (`CDERR_NOHOOK`). Without a module handle the template is looked for in the program.

## The style of Windows 3.1

The controls have the numbers of `dlgs.h`: `edt1` the name, `lst1` the files, `lst2` the folders, `cmb1` the types, `cmb2` the
drives, `stc1` the folder, `chx1` read only, `pshHelp`. A template may leave out or hide any of them.

- The hook gets every message first, `WM_MEASUREITEM` before `WM_INITDIALOG` too; an answer other than 0 ends its handling.
  `WM_INITDIALOG` is the exception: the hook gets it last, with the lists filled and the `OPENFILENAME` in `lParam`; its answer decides
  about the focus.
- `lst2` has a line for the root (`c:\`), one for each folder down to the one shown, which is chosen, then the folders in it. The lists
  are filled in order, whatever their sort style.
- Owner-drawn lists are drawn by the dialog: lines 16 pixels high for `lst2` and `cmb2`, as high as the font for `lst1`. An open folder
  stands before the lines of the path, a closed one before the others, 4 pixels further right for each level. The line chosen in
  `lst2` is marked only while the list has the focus. A name in capitals only is drawn in small letters.
- A double click opens a folder; so does Enter after another line was chosen, while the list has the focus. A click only chooses.
- The folder shown is the current folder of the program all the time.
- A drive is opened when the list of `cmb2` closes, at the drive's own current folder.
- `edt1` starts with the pattern of the type. A pattern typed there filters, a folder typed there is opened.
- The registered message `commdlg_LBSelChangedNotify` tells the hook of a choice, with the control in `wParam` and the line in the low word of `lParam`;
  the high word is 0, or 2 for files of a list with several. It comes for the type and the drive before `WM_INITDIALOG` as well.
- `commdlg_FileNameOK` comes with the name already stored; an answer other than 0 keeps the dialog open.
- Help sends `commdlg_help` to the owner.
- A hook may end the dialog itself with `EndDialog`: 1 is success, any other value is Cancel.
- Without a type and with a name given, `lst1` shows only files of that name.
- Several files come back as `folder name name` with spaces; a name with a space in it is listed as its short name.
- `OFN_LONGNAMES` is set on return, and `OFN_EXTENSIONDIFFERENT` when the extension is not `lpstrDefExt`.

## The Explorer style

- The hook belongs to a child window as large as the dialog's client area, under its controls. It is made from the template, or
  empty without one, and gets its `WM_INITDIALOG` before the dialog is filled.
- The dialog's own controls take 420 by 267 pixels at the usual font, 239 without the row of the check box and Help.
  A template without `stc32` goes below them. With `stc32` they go where it is: it grows to their size, controls right of it move
  right and those below it down.
- `WM_NOTIFY` to the hook: `CDN_INITDONE`, `CDN_FOLDERCHANGE` and `CDN_SELCHANGE` at the start; `CDN_FOLDERCHANGE` and `CDN_SELCHANGE` for a
  folder; `CDN_TYPECHANGE`, then `commdlg_LBSelChangedNotify`, for a type; `CDN_HELP`, then `commdlg_help` to the owner; `CDN_FILEOK`, then `commdlg_FileNameOK`.
  The last two refuse the name with an answer other than 0 (`DWL_MSGRESULT`).
- `CDM_GETSPEC`, `CDM_GETFILEPATH`, `CDM_GETFOLDERPATH` and `CDM_GETFOLDERIDLIST` answer the size needed, the 0 included. Without a name the file path is the folder.
  `CDM_SETCONTROLTEXT`, `CDM_HIDECONTROL` and `CDM_SETDEFEXT` do what they say.

## Afterwards

The folder looked at last stays the current one, after Cancel too, unless `OFN_NOCHANGEDIR` is given.
`lpstrFileTitle` is left alone when several files were chosen.

## What differs on win98rw

- The Explorer style shows a plain list with a combo box of drives, not the shell's view: there is no `lst2`, tool bar or `CDN_INCLUDEITEM`.
- The hook of the old style gets the program's own `OPENFILENAME`, SE a copy: the offsets are already there at `commdlg_FileNameOK`.
- SE writes a folder it reached by its drive in small letters (`c:\cdt`) and refills some lists by posted messages. Here the names stay as they are on the disk and
  the lists are filled at once.
- `cmb2` shows the label of hard disks; it was not seen on SE, whose test disk had none.
- `commdlg_ShareViolation` is not sent. Hooks and templates of 16-bit programs, of `ChooseColor` and of `ChooseFont` are not used.
