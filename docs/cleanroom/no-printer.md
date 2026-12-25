# Without a printer and without a modem

[Specifications](README.md) · [TAPI32](tapi.md) · [Less common exports](../testing/win32.md#less-common-exports)

win98rw has no printing and no modem or network support. A program that
asks for one of them must be told so in the way Windows 98 tells it, so
that it takes the path its authors tested: a disabled Print command, a
dialog without a modem in its list. This page says what each group of calls
answers. It was measured on Windows 98 SE without a printer, a modem and a
Dial-Up Networking connection, in QEMU with COM1 and LPT1, by calling the
exports: APIPROBE groups `spool`, `printer` and `modem`
([nodev.c](../../tools/apiprobe/nodev.c)) for Win32 and NODEV16
([nodev16.c](../../tools/nodev16/nodev16.c)) for Win16. Both are part of the
[tests](../structure/tests.md) and compare every line with SE's.

My Computer does not show a Printers folder, which SE has: there is
nothing to put into it.

## WINSPOOL.DRV

`w32/winspool/`. All 105 documented exports are there.

- Every `...W` function, the forms, `ResetPrinter`, the change
  notifications, `AddPrinterConnection`, `ConnectToPrinterDlg`,
  `CreatePrinterIC` and what goes with them return 0 with
  `ERROR_CALL_NOT_IMPLEMENTED` (120), as on SE (`stub98.c`).
- `EnumPrinters` checks its arguments in this order: level 4 is error 50
  and leaves the counts alone; a level other than 1, 2 and 5 is error 124;
  flags with `PRINTER_ENUM_DEFAULT` or `PRINTER_ENUM_REMOTE` are error 123;
  otherwise it succeeds with 0 bytes and 0 printers. Only
  `PRINTER_ENUM_NAME` at level 1 lists something: the place for local
  printers.
- `OpenPrinter` fails with 87 for every name and leaves the handle alone.
  Every call with a printer's handle fails with 6. `GetPrinterData` and
  `SetPrinterData` return 0, success, for a wrong handle on SE too;
  `GetPrinterData` says 0 bytes.
- `DocumentProperties` and `DeviceCapabilities` return -1 without an error,
  `AdvancedDocumentProperties` -1 with error 6.
- `EnumPorts` lists `FILE:` and the ports the machine has, of the monitor
  `Local Port`; `EnumMonitors` that monitor at level 1; the print processor
  is `WinPrint` with the data types `RAW` and `EMF`; there are no printer
  drivers. The directories of drivers and print processors are the system
  directory.
- Nothing can be added. Without arguments the calls answer as SE. With
  valid ones SE would install the printer, driver or monitor; here
  `AddPrinter` fails with 1797 (unknown printer driver) and the others with
  5 (access denied). These two codes are our choice.

## Dialogs (COMDLG32)

`PrintDlgA` and `PageSetupDlgA` return FALSE with the extended error 1008h
(`PDERR_NODEFAULTPRN`), after a message box with one button that says there
is no printer. There is no box with `PD_RETURNDEFAULT` or `PD_NOWARNING`
(`PSD_NOWARNING` for the page setup, whose `PSD_RETURNDEFAULT` does show
it). `PrintDlgA` clears `hDC` and keeps `hDevMode` and `hDevNames`. No
structure is extended error 2, a wrong size 1, `PD_RETURNDEFAULT` with a
device mode 1003h. The two `...W` functions fail with extended error 2.

## Device contexts (GDI32)

`CreateDC` and `CreateIC` know one device, the screen: the driver `DISPLAY`
(in any case), or `\\.\DISPLAY1` as the driver or, without a driver, as the
device. `WINSPOOL` and a device without a driver give 0 and leave the last
error alone, another driver's name 0 with error 2. The port does not
matter. SE does not return from `CreateDC` with the driver `\\.\DISPLAY2`
or `SYSTEM`; here that is an unknown driver.

| Call | DC of the screen or memory | No DC |
|---|---|---|
| `SetAbortProc` | 1 | -1, error 87 |
| `StartDoc` | -1, error 87 | -1 |
| `StartPage` | -1 | 0 |
| `EndPage`, `EndDoc`, `AbortDoc` | -1 | -1 |
| `ResetDC` | not 0 for the screen, 0 for memory | 0 |

The escapes of a print job never reach the display driver. `Escape` returns
-1 for a code nobody knows and 0 for `GETPHYSPAGESIZE`, `GETPRINTINGOFFSET`
and `GETSCALINGFACTOR`; `ExtEscape` returns 0 for an unknown code. The
exact table, with the codes that also set error 87, is `escape()` in
`w32/gdi32/compat.c`.

## Ports (KERNEL32)

- `CreateFile` of `COM1`-`COM9` and `LPT1`-`LPT9`, with a colon or not,
  fails with error 2 for a port the BIOS did not find (0040:0000). DOS has
  the devices COM1-COM4 and LPT1-LPT3 in any case, so opening them used to
  succeed. A port that is there opens as before, and the
  [serial link](../SERIAL.md) does not go this way.
- `GetDefaultCommConfig` and `CommConfigDialog` fail with 87 for a name
  that is not a serial port's, such as a modem's. They do so for a serial
  port too, since there is no VCOMM.

## Device classes, registry, WIN.INI

`SetupDiGetClassDevs` gives an empty list for the classes Modem and
Printer: the first `SetupDiEnumDeviceInfo` fails with 259.
`SetupDiClassGuidsFromName` knows the names of the classes; for an unknown
name it succeeds with 0 classes. The keys `Control\Print` with
`Environments`, `Monitors`, `Printers` and `Providers`, and
`Services\Class\Modem` and `\Printer` exist and are empty. WIN.INI has a
`[Ports]` section, but no `device=` line, `[devices]` or `[PrinterPorts]`.

## RASAPI32.DLL

`w32/rasapi32/`. The functions return their code and leave the last error
alone; those with W return 120.

- `RasEnumConnections` and `RasEnumDevices` succeed with 0 entries and 0
  bytes. This is what programs ask to learn whether the machine is online.
- What needs the phone book (`RasEnumEntries`, `RasDial`,
  `RasGetEntryDialParams`, `RasCreatePhonebookEntry`, ...) returns 621, the
  phone book cannot be opened. `RasDial` sets the handle to 0.
- A connection's handle is always wrong: 6. The size of `RASCONN` is 412,
  another one is 610; that of `RASCONNSTATUS` 160, another one 632.
- `RasGetEntryProperties` gives the size, 1768, with 603; an entry's name
  is unknown: 87. `RasValidateEntryName` accepts a name that is not empty
  and has none of `\ / : * ? " < > |`, others are 123.
- `RasGetErrorString` has a text for 600 to 750 and returns 87 for other
  numbers. The texts are our own.

## 16-bit code

`w16/nodev16.c`. `CreateDC` and `CreateIC` as in GDI32. `StartDoc` returns 1
on any DC, and the pages then fail with -1. `Escape` without a DC is -1; on
a DC `STARTDOC` and `SETABORTPROC` are 1, `NEWFRAME`, `ABORTDOC` and `ENDDOC`
-1 and other codes the display driver's answer. The spooler's calls return
0 for a job that is none. `PrintDlg` shows the same box and gives 1008h, a
wrong or no structure 1; it does not touch the structure.

`OpenComm` returns -1 (`IE_BADID`) for a port that is not there. For one
that is there SE opens it; here it returns -10 (`IE_HARDWARE`), as
COMM.DRV and VCOMM are missing. The calls with an identifier that is not
open answer as SE's. `BuildCommDCB` works.

## Differences

- `QueryDosDevice` names only the ports that are there; SE takes any
  `COMn` and `LPTn`.
- `GetFileAttributes` fails with 1 for `\\.\name` (SE 5) and with 2 for
  `LPT4` to `LPT9` (SE 3).
- `SETCOLORTABLE` and `GETCOLORTABLE`: SE's display driver says that it
  knows escape 5; ours returns 0.
- `RasGetCountryInfo` knows no country (740), like `lineGetCountry`
  [in TAPI32](tapi.md#limits). SE has the list.
- `Hardware\DeviceMap\SerialComm` and `CurrentVersion\Telephony` are not in
  the registry.
- `_lopen` of a missing port fails in 16-bit code too; SE's opens the DOS
  device there.
- TAPI.DLL, the 16-bit telephony interface, does not exist.

Not measured: writing to a parallel port with nothing attached (QEMU's
always reports a ready printer).
