# Versions of 16-bit files

[Clean-room specifications](README.md) · [Documentation](../README.md)

What programs learn about the version of a 16-bit (NE) file, and the files
`GDI.EXE`, `USER.EXE` and `KRNL386.EXE` that exist only to be asked. Code:
`w32/version/version.c`, `w16/sys16.c` (VER), `w16/ne.c`, `tools/mksysne.py`.

Sources: the Windows 3.1 SDK ("Version Information", "Executable-File Header
Format"), and answers of Windows 98 SE to two probes on QEMU (25 December
2026), one a 32-bit and one a 16-bit program. The version resources of SE's
three files were read as data; no code was looked at.

## The files

InstallShield 5's 16-bit `SETUP.EXE` takes the language of the system from the
version of `GDI.EXE`, asked for by its bare name (`\VarFileInfo\Translation`).
Without the file it stops with "Setup is unable to initialize the language
dialog box. Error 106". Tomb Raider II's setup does so.

- `C:\WINDOWS\SYSTEM` has `GDI.EXE`, `USER.EXE` and `KRNL386.EXE`. Each is an
  NE library without segments and with one resource, its version. The modules
  themselves are in `W16HOST.DLL`.
- The language is 0409h and the code page 04E4h, as in the English SE.
- The version is 4.10.2222, what `GetVersion` says. On SE the three differ
  (4.10.2225, 4.10.2231 and 4.10.1998). Company and product are "win98rw".

## The block

A 16-bit block has nodes of: WORD length, WORD length of the value, an ANSI
key, padding to 4 bytes, the value, padding, the children. There is no type
word. The length of a string value counts its final zero.

| Call | On SE, and here |
|---|---|
| `GetFileVersionInfoSizeA` of an NE file | the block's own length; the handle 0 |
| `GetFileVersionInfoA` | the block as it is in the file |
| `VerQueryValueA` | finds nodes in it, with the letters' case ignored, and gives pointers into the block |
| `VerQueryValueW` | FALSE, error 120. On SE it fails for a 32-bit file too; here it works for those |
| an NE file without a version | 0, error 161 |

SE leaves error 161 after a success for an NE file too, and Win16's
`GetFileVersionInfoSize` gives the resource's place in the file as the handle;
here the error is untouched and the handle 0. A file that is no executable
gives error 11 on SE and 1812 here.

## The modules

| Win16 call | Answer on SE, and here |
|---|---|
| `GetModuleFileName` of KERNEL, USER, GDI | `C:\WINDOWS\SYSTEM\KRNL386.EXE`, `USER.EXE`, `GDI.EXE` |
| `GetModuleHandle("KRNL386.EXE")` | KERNEL; `"KRNL386"` finds nothing |
| `LoadLibrary` of one of the files, with or without a path | the module that is there already |

For the other built-in modules (KEYBOARD, MMSYSTEM, SHELL, VER ...)
`GetModuleFileName` gives the module's name, where SE gives its file: win98rw
has no such files. Our 32-bit `KERNEL32.DLL`, `USER32.DLL` and `GDI32.DLL` have
no version resource; SE's have.

Tests: APPTEST 43 (32-bit), W16TEST 59 through `W16DLG.DLL` (16-bit).
