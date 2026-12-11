# The clipboard for DOS programs (INT 2Fh AX=17xxh)

In a Windows 3.x, 95 or 98 DOS box, a DOS program can use the Windows
clipboard through INT 2Fh functions 1700h-1709h, which the Windows
program that runs DOS boxes provides. Text editors (Emacs for DOS, some
word processors), file managers and clipboard utilities use them: copy in
the DOS program, paste in Notepad, and the other way round. Code:
`kernel/vmclip.c`, the window's side in `apps/dosprmpt/dosprmpt.c`, the
KERNEL32 wrappers in `w32/kernel32/dosvm.c`. Test: `DOSCLIP.COM` run in a
DOS window by GUITEST/DOSPRMPT's test mode.

Sources, all public: Ralf Brown's Interrupt List (INT 2Fh AX=1700h-170Ah,
"WINOLDAP" functions, and the clipboard format numbers), the Win32
clipboard documentation (formats `CF_TEXT` 1 and `CF_OEMTEXT` 7, text
ends with a zero; `GetClipboardSequenceNumber`). Points marked "our
choice" are not specified there.

## The calls

All return in AX; a failed call returns AX=0. Registers not named are
kept. From V86 code ES:BX is a real-mode pointer; from a DPMI client's
protected mode (the INT 2Fh it makes) a selector:offset, with EBX in a
32-bit client (our choice, as the other INT 2Fh calls our DPMI host
answers itself).

| AX | Call | In | Out |
|---|---|---|---|
| 1700h | version | | AX=1700h: no clipboard; else AL major, AH minor. We answer 0101h (our choice). |
| 1701h | open | | AX nonzero opened; 0 another program has it open |
| 1702h | empty | | AX nonzero done |
| 1703h | set data | DX format, ES:BX data, SI:CX size | AX nonzero stored |
| 1704h | size of data | DX format | DX:AX bytes, 0 none |
| 1705h | get data | DX format, ES:BX buffer (as big as 1704h said) | AX nonzero copied |
| 1708h | close | | AX nonzero |
| 1709h | compact | SI:CX bytes wanted | DX:AX the most that fits, 0 none |

## Our behaviour

- One clipboard for every DOS VM and the desktop: what one DOS window
  copies, another DOS window and every Windows program can paste.
- A VM opens it (1701h) and closes it (1708h). While a VM has it open,
  another VM's 1701h fails, as on Windows. The VM that ends closes it.
  Calls 1702h-1705h work without 1701h too (our choice: lenient, as some
  programs skip it).
- Any format number up to 0FFFFh is kept (several at once), up to 256 KiB
  in all (our choice); 1709h answers what is left. Only the text formats
  `CF_TEXT` (1) and `CF_OEMTEXT` (7) reach Windows programs; the others
  stay between DOS programs (our choice: a DOS program's bitmap format is
  not the Windows one).
- A text format asked for that is not there is answered from the other
  text format, unconverted (our choice). Windows programs' text comes in
  both, converted by USER32.
- Text from Windows ends with its zero; the size includes it.

## With the desktop

The kernel keeps the data; the DOS window (DOSPRMPT) copies between it and
USER32's clipboard while it runs, at its 55 ms poll:

- When USER32's clipboard sequence number changes (and it was not the
  window's own copy), the window sends its `CF_TEXT` and `CF_OEMTEXT` to
  the kernel (INT 2Fh AX=D916h); an empty clipboard sends nothing. The
  kernel refuses it while a DOS program has changed the clipboard and the
  change has not gone to Windows yet, or a VM has it open.
- When a DOS program has changed the clipboard (1702h, 1703h), a window
  takes the change once (AX=D915h) and puts the text formats on USER32's
  clipboard (an empty list empties it).

Vendor functions (our own, INT 2Fh AH=D9h from Win32, as the others):

- D915h: ES:DI buffer, ECX size. If a change is waiting: EDX = bytes of
  the list; it is copied and the change counts as taken when ECX is
  enough, else error 7. Error 8: no change waiting.
- D916h: DS:SI list, ECX bytes. Error 8 as above.

The list: entries of a word format, a doubleword size, the bytes; a word 0
ends it.
