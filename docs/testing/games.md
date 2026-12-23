# Games and applications

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

## Winamp and IrfanView

The programs are not part of the project: take them from your own copies
(Winamp 2.9x with `IN_MP3.DLL` and `OUT_WAVE.DLL`, IrfanView 4.44
`i_view32.exe`). Put them anywhere on C:; the shell's Start menu
(`C:\WINDOWS\SHELL.INI`) expects Winamp in `C:\PROGRA~1\WINAMP` and
IrfanView in `C:\PROGRA~1\IRFANV~1`. Or start them from DOS with
`W32RUN WINAMP.EXE`, `W32RUN I_VIEW32.EXE PICTURE.JPG`. Winamp plays MP3
through WINMM (set `BLASTER` for a Sound Blaster) with its skin,
equalizer, playlist and preferences; IrfanView opens BMP and JPEG. Known
flaw: the Winamp browser window stays empty. `W32RUN APPTEST` checks the
same APIs without the programs. A call to a function we do not have
fails and leaves a line in the log, or ends the program with a box
([API gaps](win32.md#api-gaps)); send the line.

`APPTEST` check 43 reads its own version resource twice, once at the
start of an allocation and once two bytes into it. The second read
checks the fixed version 1.2.3.4, the product name APPTEST through
both VerQueryValueA and VerQueryValueW, and the language and code
page through VerQueryValueW. This reproduces the alignment of the
[BASE version query](../cleanroom/win16-display.md#display-version-query)
without a display driver.

### IrfanView's setup program

The setup program of IrfanView 4.44 works on win98rw as on Windows 98 SE. It needs `MFC42.DLL`, which SE has and win98rw does
not: install the Visual C++ 6.0 runtime first ([VCREDIST.md](../VCREDIST.md)), or put your own copy beside the program.
Go through all pages ("What's new" is the second, with a rich edit control; the third has the list of extensions with both scroll arrows),
and start IrfanView from the last one. Its toolbar must have a grey ground.
It also puts shortcuts into the Desktop folder, but win98rw's desktop shows only the icons of `SHELL.INI`.

## GTA (Windows version)

The Windows version of Grand Theft Auto (the 1997 game as re-released
in 2002: `Grand Theft Auto.exe`, SciTech MGL over DirectDraw, Miles
sound, Smacker video) is not part of the project either. Copy its
folder anywhere on C: of a system disk of 200 MB or more; it needs the
registry entries its setup writes (`HKLM\SOFTWARE\DMA Design\Grand
Theft Auto`: `Language`, and the key scan codes in `Controls`). It
goes the Windows 95/98 way, through SciTech WinDirect (`WDIR32.DLL`
thunks to the 16-bit `WDIR16.DLL`, see
[cleanroom/win16-thunks.md](../cleanroom/win16-thunks.md)), and runs in
QEMU on the P-MMX profile: menus, the city, sound, the arrows and Ctrl.
`SET W98RW_W16TRACE=1` in `AUTOEXEC.BAT` logs the 16-bit side (every
Win16 call and INT 21h) to the debug console.

## Games

Which games were run, how far each got and what is open:
[GAMES.md](../GAMES.md). None is part of the project; use your own copies.
To try one on a laptop or in an emulator:

- **Room.** `make system SYSTEM_MB=2000` makes a system disk with room
  for installed games (at most 500 on a BIOS without LBA, see [the system disk](boot.md#the-system-disk)).
- **The CD.** A real drive on the laptop; in QEMU `-cdrom GAME.ISO`, in
  86Box an image with a cue sheet, which keeps the audio tracks. With
  one partition on the disk the drive is D:.
- **A Windows game.** Start → Run (or the file manager): the CD's setup
  program. The shortcuts it makes show under Start → Programs.
- **A DOS game.** Start it from the file manager, or type its name in
  MS-DOS Prompt; Alt+Enter takes it to the full screen and back. For
  sound set `BLASTER` first ([Sound](sound.md#sound-blaster-16-from-dos)).
- **A DOS game that needs VCPI** (it ends at once in the window, and the
  window then offers MS-DOS mode): Yes ends the desktop, runs the game
  alone and starts the desktop again when it ends; the game is
  remembered ([VCPI.md](../VCPI.md#ms-dos-mode)).
- **From a DOS window** a Windows program starts by its name, and
  `START [/W] NAME` starts a program or opens a document.

Send the game's name and version, how far it got, a photo of what went
wrong and the kernel log ([`C:\W98RW.LOG`](boot.md#the-kernel-log)), or at least its last lines.
