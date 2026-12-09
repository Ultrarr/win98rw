# Icons

The system's icons: one `.ico` per picture, each with 32x32 and 16x16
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
| `my-computer`, `control-panel`, `dos-prompt`, `run`, `shut-down`, `notepad`, `app-fm`, `app-regedit` | SHELL.EXE | desktop items, chosen by the command (`item_icon` in `shell/shell.c`); other programs show their own icon |
| `program-group`, `games-group` | SHELL.EXE | not shown yet (Start menu icons) |
| `tray-lang-en-us`, `tray-lang-ru` | SHELL.EXE | the keyboard layout next to the clock |
| `app-shell` | SHELL.EXE | its program icon |
| `app-fm` | FM.EXE | program and window icon |
| `control-panel` | CONTROL.EXE | program and window icon |
| `dos-prompt` | DOSPRMPT.EXE and .DLL | program and window icon |
| `app-regedit`, `my-computer`, `folder`, `folder-open`, `reg-string`, `reg-binary` | REGEDIT.EXE | program icon, the key tree and the value list |
| `file-generic`, `folder`, `drive-hdd`, `drive-floppy35`, `folder-open`, `drive-cdrom`, `drive-removable`, `drive-ram`, `drive-floppy525`, `my-computer`, `desktop`, `file-*` | SHELL32 200-227, in the order of `SI_*` (`w32/shell32/shell.h`) | `SHGetFileInfo`, `ExtractIcon` and the system image list: drives by `GetDriveType`, files by extension (`ext_icons` in `w32/shell32/fileinfo.c`) |

Not used yet: `app-drvinst` (also meant for the Control Panel's Drivers
page), `cpl-display`, `cpl-sound`, `cpl-mouse`, `cpl-language` (Control
Panel page buttons), `overlay-shortcut`, `tray-keyboard`,
`tray-lang-en-gb`.

The icon list also named `app-control` (= `control-panel`),
`app-dosprmpt` (= `dos-prompt`), `cpl-drivers` (= `app-drvinst`) and
`file-program` (= `sys-app`): the same pictures, kept once.

Still to make: the mouse pointers (`.cur`) and the COMCTL32 toolbar
strips.
