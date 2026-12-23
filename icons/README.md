# Icons

The system's icons, mouse pointers (`cursors/`) and toolbar images
(`toolbars/`). Icons: one `.ico` per picture, each with 32x32 and 16x16
images in 16 colours (4 bit, the VGA palette) and 256 colours (8 bit, the
VGA colours plus the 6x6x6 cube), so they do not dither on 16- and
256-colour screens. `desktop`, `games-group`, `reg-*`, `shell-start` and
`tray-*` have only the 16x16 images. USER32 picks the size asked for, then
the most colours up to the screen's depth (`LookupIconIdFromDirectoryEx`
in `w32/user32/res.c`).

They were made for win98rw with an image generator from the brief in the
project's icon list (original pictures in the style of a 1995-1999
desktop: no Windows flag, no trademarks, no words), then cut to exact
pixels and palettes. They are part of win98rw and under its license
(`THIRD_PARTY.md`).

## Where each one is used

The `.rc` files name them by path from the top directory; the Makefile
rebuilds a resource when an icon changes.

| Icon | Resource | Shown |
|---|---|---|
| `sys-app` | USER32 32512 (IDI_APPLICATION), SHELL32 202 | programs without an icon; `.EXE` files |
| `sys-error`, `sys-question`, `sys-warning`, `sys-info` | USER32 32513-32516 (IDI_HAND, IDI_QUESTION, IDI_EXCLAMATION, IDI_ASTERISK) | message boxes, `LoadIcon(NULL, IDI_*)` |
| `sys-logo` | USER32 32517 (IDI_WINLOGO) | `LoadIcon(NULL, IDI_WINLOGO)` |
| `shell-start` | SHELL.EXE | the Start button |
| `my-computer`, `control-panel`, `dos-prompt`, `run`, `shut-down`, `notepad`, `app-fm`, `app-regedit` | SHELL.EXE | desktop items and Start menu items (16x16, drawn through `HBMMENU_CALLBACK`), chosen by the command (`item_icon` in `shell/shell.c`); other programs show their own icon |
| `program-group`, `games-group` | SHELL.EXE | Start menu submenus (`Games`: the joystick one) |
| `tray-lang-en-us`, `tray-lang-ru` | SHELL.EXE | the keyboard layout next to the clock |
| `app-shell` | SHELL.EXE | its program icon |
| `app-fm` | FM.EXE | program and window icon |
| `control-panel` | CONTROL.EXE | program and window icon, the win98rw Settings page button |
| `cpl-display`, `cpl-sound`, `cpl-mouse`, `app-drvinst`, `cpl-language`, `games-group`, `my-computer` | CONTROL.EXE | the page buttons: Display, Sound, Mouse, Drivers, Language, Game controllers, Device Manager |
| `dos-prompt` | DOSPRMPT.EXE and .DLL | program and window icon |
| `app-regedit`, `my-computer`, `folder`, `folder-open`, `reg-string`, `reg-binary` | REGEDIT.EXE | program icon, the key tree and the value list |
| `file-generic`, `folder`, `drive-hdd`, `drive-floppy35`, `folder-open`, `drive-cdrom`, `drive-removable`, `drive-ram`, `drive-floppy525`, `my-computer`, `desktop`, `file-*` | SHELL32 200-227, in the order of `SI_*` (`w32/shell32/shell.h`) | `SHGetFileInfo`, `ExtractIcon` and the system image list: drives by `GetDriveType`, files by extension (`ext_icons` in `w32/shell32/fileinfo.c`) |
| `overlay-shortcut` | SHELL32 30 | the arrow over a shortcut's icon: the desktop, `SHGetFileInfo` (`with_arrow` in `w32/shell32/fileinfo.c`) |

Not used yet: `tray-keyboard`, `tray-lang-en-gb`.

The icon list also named `app-control` (= `control-panel`),
`app-dosprmpt` (= `dos-prompt`), `cpl-drivers` (= `app-drvinst`) and
`file-program` (= `sys-app`): the same pictures, kept once.

## Pointers (`cursors/`)

32x32, 1 bit, with transparent and inverted pixels and a hotspot each.
USER32's resources 32512-32651 with Windows' `IDC_*` ids
(`w32/user32/user32.rc`): `LoadCursor(NULL, IDC_*)` gives them,
`SetCursor` hands the shape to GDI32 (`W98RW_GdiCursorShape`), which draws
it or loads it into the chip's hardware cursor. GDI32's own arrow, before
USER32 sets one, is `cur-arrow` too (`w32/gdi32/disp.c`; the chip cursor
test `scripts/cursorshot.py` reads this file). `DefWindowProc` sets the
class's pointer in a window, the resize arrows on frames; edit controls
have the I-beam.

| Pointer | `IDC_*` | Hotspot |
|---|---|---|
| `cur-arrow` | ARROW 32512 | 0,0 |
| `cur-ibeam` | IBEAM 32513 | 15,15 |
| `cur-wait` | WAIT 32514 | 15,15 |
| `cur-cross` | CROSS 32515 | 15,15 |
| `cur-uparrow` | UPARROW 32516 | 15,4 |
| `cur-sizenwse`, `cur-sizenesw`, `cur-sizewe`, `cur-sizens`, `cur-sizeall` | 32642-32646 | 15,15 |
| `cur-no` | NO 32648 | 15,15 |
| `cur-hand` | HAND 32649 | 12,3 |
| `cur-appstarting` | APPSTARTING 32650 | 0,0 |
| `cur-help` | HELP 32651 | 0,0 |

`cur-wait.ani` and `cur-appstarting.ani` (8 frames, 8/60 s each; only the
sand moves) are `IDC_WAIT` and `IDC_APPSTARTING` as well, as
`RT_ANICURSOR` resources of the same ids: `LoadCursor` takes the animated
one first, the plain `.cur` stays for programs that read the `RT_CURSOR`
resource. The starting pointer is also USER32's start feedback, as in
Windows: when the shell starts a program (`W98RW_StartFeedback`), the
arrow is `IDC_APPSTARTING` until that program first looks for input, ends,
or 5 s pass (`w32/user32/msg.c`). Animated pointers (resources, or `.ani` files through
`LoadCursorFromFile` / `LoadImage(LR_LOADFROMFILE)`) play their frames with
the header's rate and the optional `rate` and `seq` chunks: the step moves
on whenever any thread looks for messages and its time has come
(`cursor_tick` in `w32/user32/res.c`).

`cur-drag-move` and `cur-drag-copy` are OLE32's resources 1 and 2 (3, link,
shows the copy one; `w32/ole32/ole32.rc`): `DoDragDrop`'s default pointers
when the source answers `DRAGDROP_S_USEDEFAULTCURSORS`, `IDC_NO` where
nothing takes the drop.

## Toolbar images (`toolbars/`)

COMCTL32's standard pictures for `TB_ADDBITMAP` and `TB_LOADIMAGES` with
`HINST_COMMCTRL` (`w32/comctl32/comctl32.rc`, `toolbar.c`): `tb-std` (15:
cut, copy, paste, undo, redo, delete, new, open, save, print preview,
properties, help, find, replace, print), `tb-view` (13) and `tb-hist` (5),
in the order of Windows' `STD_*`, `VIEW_*` and `HIST_*` numbers. Strips of
16x16 and 24x24 cells, 16 colours, silver (192,192,192) is transparent;
`*_16x15.bmp` are the small ones cut to 16x15, the default toolbar size.

## Animations (`avi/`)

SHELL32's AVI resources, which programs play with the animation control
(`Animate_Open(shell32, n)`, `w32/comctl32/animate.c`), under the numbers
Windows uses: 150 a torch over a folder (file search), 151 a magnifier over
a page (search going on, 16x16), 152 a magnifier over a monitor (computer
search, 16x16), 160 a page flies folder to folder (move), 161 the same with
the page left behind (copy), 162 folder to waste basket, 163 a page leaves
the waste basket and is gone (emptying it), 164 a page leaves a folder and
is gone (delete), 165 pages over a folder change (attributes), 166 a
magnifier over a turning globe (32x32), 167-169 move, copy and delete
between a floppy and a hard disk, 170 globe to folder (download). Wide
clips are 272x60 (304x60: 163, 164, 169) at 15 frames a second, the small
ones 10.

The project's SHELL32 animation brief guided image generation for
win98rw. Each clip uses 8-bit indexed PNG frames with a shared palette
and a solid silver (192,192,192) background. The control uses the top
left pixel for `ACS_TRANSPARENT`. `tools/mkavi.py` makes each clip from its
frames: a key frame, then only the changed pixels (RLE8 deltas), about
100 KB for all 14. The frames are kept outside the repository (the
project's files, `shell32-avi/`); to change a clip, run
`tools/mkavi.py icons/avi/N.avi FPS frames/N_*.png`.
