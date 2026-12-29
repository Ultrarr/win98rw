# Clean-room specifications

[Rules](../CLEANROOM.md) · [Documentation](../README.md)

Write specifications in words, using any source. Use only the resulting
specifications when implementing the described behaviour. Change a
specification together with its code.

| Specification | What is written from it |
|---|---|
| [cleanroom/vxd-services.md](vxd-services.md) | VXDLDR, V86MMGR, semaphores, port trapping, IRQ ownership, EBDA; what display and sound VxDs link to: page services, events and time-outs, the SHELL, VWIN32, VTD, VKD, VMD, NTKERN and DirectDraw devices; fault and NMI handlers, V86 pages, time slices (`kernel/vxdldr.c`, `v86mmgr.c`, `vmmpage.c`, `vmmev.c`, `vmmfault.c`, `vmmv86.c`, `vmmsched.c`, `vxdsys.c`, parts of `vmm.c`, `vpicd.c`, `vm.c`) |
| [cleanroom/vdd.md](vdd.md) | VDD, mini-VDD, VFLATD (`kernel/vdd.c`) |
| [cleanroom/configmg.md](configmg.md) | CONFIGMG: the PCI display devnode, the 16-bit protected mode API, disabled devices, the device status and resources CFGMGR32 gives programs (`kernel/configmg.c`, `w32/cfgmgr32/`) |
| [cleanroom/isapnp.md](isapnp.md) | ISA Plug and Play: isolation, resource data, the nodes and their configurations as on SE (`kernel/isapnp.c`) |
| [cleanroom/disk.md](disk.md) | the kernel's own disks: ATA, the cache, FAT, DOS's redirector interface, volume locks, the Win32 file calls (`kernel/ata.c`, `bcache.c`, `fat.c`, `kfs.c`) |
| [cleanroom/pccard.md](pccard.md) | PCMCIA sockets behind an Intel 82365 or a compatible controller, and CompactFlash and other ATA cards in them as disks that come and go (`kernel/pccard.c`, `pccard.h`, `ata.c`) |
| [cleanroom/ifsmgr.md](ifsmgr.md) | IFSMgr and VCACHE for file system drivers: registration and mounting, requests and parsed paths, Win32, DOS and ring-0 callers, hooks, events, the cache blocks (`kernel/ifsmgr.c`, `vcache.c`, `ifs.h`) |
| [cleanroom/ems.md](ems.md) | LIM EMS 4.0 (INT 67h) as the kernel gives it, the `EMMXXXX0` device, upper memory blocks in DOS's memory chain (`kernel/ems.c`) |
| [cleanroom/winexec.md](winexec.md) | Windows programs started from a DOS window: INT 21h AX=4B00h of a PE or NE file, `START [/W]`, the request the DOS window answers (`kernel/winexec.c`, `apps/dosprmpt/`, `tools/start/`) |
| [cleanroom/apm.md](apm.md) | Power management through the APM BIOS: connecting its 32-bit interface, its events, standby and suspend, `GetSystemPowerStatus`, `SetSystemPowerState`, `WM_POWERBROADCAST`, vendor API 460h–463h (`loader/w98rw.asm`, `kernel/apm.c`, `w32/user32/power.c`, `shell/shell.c`) |
| [cleanroom/gart.md](gart.md) | AGP: the VMM's GART services, Windows 98's chipset GART miniports (`GARTMiniports`, `PCIMP.PCI`) and what they import from `PCI.DLL`, vendor API 464h–467h (`kernel/gart.c`, `ntkern/ntoskrnl/pci.c`, `ntkern/pci/`) |
| [cleanroom/vds.md](vds.md) | Virtual DMA Services (INT 4Bh AX=81xxh) for 16-bit drivers and Win32 programs (`kernel/vdmad.c`) |
| [cleanroom/dosclip.md](dosclip.md) | The clipboard of DOS programs: INT 2Fh AX=1700h-1709h, shared with Windows programs through the DOS window (`kernel/vmclip.c`, `apps/dosprmpt/`) |
| [cleanroom/dde.md](dde.md) | DDE: the `WM_DDE_*` messages and their packed parameters between processes, DDEML over them, Program Manager's DDE commands and requests that make Start menu groups, the messages and DDEML for 16-bit programs (`w32/user32/dde.c`, `ddeml.c`, `w32/shell32/progman.c`, `w16/dde16.c`) |
| [cleanroom/debug-api.md](debug-api.md) | The Win32 debugging API: who debugs what, the debug events and their order, exceptions with a debugger (first and last chance, the context), `INT 3` and the single step, memory of another process (vendor API 324h), the just-in-time debugger of WIN.INI `[AeDebug]` (`w32/kernel32/debug.c`, `kernel/dpmi.c`) |
| [cleanroom/lfn.md](lfn.md) | long file names for DOS programs: INT 21h AX=71xxh on the kernel's drives, paths, searches, aliases (`kernel/lfn.c`) |
| [cleanroom/subst.md](subst.md) | SUBST drives: `DefineDosDevice`, INT 21h AX=71AAh, how Win32 and DOS programs see them, `SUBST.COM`, vendor API 480h (`kernel/subst.c`) |
| [cleanroom/wininit.md](wininit.md) | `WININIT.INI`: files in use replaced and deleted at the next start, how programs write its entries, `WritePrivateProfileString` (`tools/wininit/wininit.c`, `common/ini.c`, `w16/setupx16.c`) |
| [cleanroom/dsfx.md](dsfx.md) | DirectSound 8 effects: `SetFX`, `GetObjectInPath`, `AcquireResources`, the processed copy in the mixer, the nine standard DMOs (chorus to Waves reverb) with their COM interfaces, parameters, envelopes and integer sound processing (`w32/dsound/fx.c`, `w32/dsdmo/`) |
| [cleanroom/isofs.md](isofs.md) | CD-ROM drives: ATAPI, the CD-ROM DCB, ISO 9660 and Joliet, MSCDEX for DOS, VCDFSD and Windows 98's CDFS.VXD (`kernel/ata.c`, `ios.c`, `isofs.c`, `kfs.c`, `vcdfsd.c`) |
| [cleanroom/ios.md](ios.md) | the I/O supervisor for Windows 98's layered disk drivers: registration, DCBs and calldowns, requests, the kernel's disks as IOS devices, ESDI_506.PDR for the CD-ROM channel (`kernel/ios.c`, `ios.h`, `iosent.asm`) |
| [cleanroom/dioc.md](dioc.md) | `DeviceIoControl` from Win32 programs to VxDs: `\\.\NAME` and `\\.\FILE.VXD`, `W32_DEVICEIOCONTROL`, `DIOCParams` (`kernel/dioc.c`, `w32/kernel32/api.c`) |
| [cleanroom/win16-display.md](win16-display.md) | the Win16 host for display drivers: NE, 32↔16 transitions, KERNEL, DIBENG (`w16/`) |
| [cleanroom/win16-thunks.md](win16-thunks.md) | flat thunks from Win32 programs to their 16-bit DLLs: `QT_Thunk`, `LoadLibrary16`, thunk compiler pairs (`ThunkConnect32`, `FT_Thunk`, `SMapLS`), the Win16 USER/GDI subset with `Death`/`Resurrection`, INT 21h of 16-bit code; what W16HOST's built-in modules give (stubs, the Win16 lock, dialogs, small modules); Win16 tasks; device property pages and the Device Manager (`w32/kernel32/thunk16.c`, `w16/`, `w32/w16run/`, `tools/control/`) |
| [cleanroom/file-versions.md](file-versions.md) | versions of 16-bit files: the block of an NE file, `GDI.EXE`, `USER.EXE` and `KRNL386.EXE` in `SYSTEM`, the module names behind them (`w32/version/version.c`, `w16/sys16.c`, `w16/ne.c`, `tools/mksysne.py`) |
| [cleanroom/typelib.md](typelib.md) | type libraries in `OLEAUT32.DLL`: the MSFT format, `LoadTypeLib`, `RegisterTypeLib` and the registry keys (`w32/oleaut32/typelib.c`) |
| [cleanroom/tapi.md](tapi.md) | `TAPI32.DLL` on a system without a telephony device: what each group of calls answers, as on Windows 98 SE without a modem (`w32/tapi32/tapi32.c`) |
| [cleanroom/no-printer.md](no-printer.md) | what programs are told without a printer and a modem, as on Windows 98 SE: the spooler, printing dialogs, printer DCs and escapes, ports, device classes, `RASAPI32.DLL`, the same for 16-bit code (`w32/winspool/`, `w32/rasapi32/`, `w16/nodev16.c`) |
| [cleanroom/szdd.md](szdd.md) | files compressed by `COMPRESS.EXE` (`.DR_`, `.VX_`) on driver disks: the SZDD header and its LZSS (`tools/drvinst/szdd.c`) |
| [cleanroom/setupx.md](setupx.md) | the Windows 95 setup engine's 16-bit SETUPX for INF installers: INF files, logical disks, `GenInstall`, the copy queue, the device installer's `Di*` functions, `InstallHinfSection`, `SUReg*` (`w16/setupx16.c`) |
| [cleanroom/mmsystem-drivers.md](mmsystem-drivers.md) | native Windows 98 sound drivers: the 16-bit installable driver's entry points and messages, what it calls, what its VxD needs from the kernel, MIDI output and the mixer (`w32/winmm/drv16.c`, `w16/user16.c`) |
| [cleanroom/ddhal.md](ddhal.md) | DirectDraw over a display driver's own HAL: the escapes, the 16-bit side, the HAL DLL (`w16/ddhal16.c`, `w32/ddraw/native.c`) |
| [cleanroom/d3dhal.md](d3dhal.md) | Direct3D over a display driver's own HAL: device lists and caps, the DrawPrimitives2 stream, clipping, filters, execute-buffer states, global flags (`w32/d3dim/hal.c`, `legacy.c`, `pipe.c`, `cmd.c`, `geom.c`, `light.c`) |
| [cleanroom/opengl.md](opengl.md) | OpenGL through the display driver's own OpenGL driver (ICD): how it is found, pixel formats, contexts, the table of functions, errors, what the drivers need (`w32/opengl32/`) |
| [cleanroom/opengl-software.md](opengl-software.md) | OpenGL in software: its place behind OPENGL32.DLL, the 24 pixel formats, buffers, what is as on SE and what differs, speed (`w32/w98gl/`) |
| [cleanroom/3dfx.md](3dfx.md) | the 3dfx Banshee and Voodoo 3 display drivers, run unchanged: what they ask of the VMM, CONFIGMG, DPMI, GDI32 and DDRAW, against Windows 98 SE (`kernel/vmm.c`, `kernel/pcivxd.c`, `w32/gdi32/drv.c`, `w32/ddraw/hel.c`) |
| [cleanroom/ati-base.md](ati-base.md) | ATI's Windows 98 display driver packages on the Rage Pro, run unchanged: how the driver behaves, the controls on Windows 98 SE and where win98rw differs (`w32/ddraw/native.c`, `hel.c`, `blt.c`, `kernel/dpmivideo.c`) |
| [cleanroom/pens.md](pens.md) | GDI pens as Windows 98 draws them: one-pixel lines and dash styles, wide pens and their nib, wide rectangles, ellipses and rounded rectangles, the polygon fill rule, wide pens in paths, `CreatePen`/`ExtCreatePen`/`GetObject` (`w32/gdi32/pen.c`, `draw.c`, `curve.c`, `obj.c`) |
| [cleanroom/hatches.md](hatches.md) | Hatched brushes: the six patterns, their colours, the background mode, and the brush origin of every patterned brush (`w32/gdi32/draw.c`, `obj.c`) |
| [cleanroom/msimg32.md](msimg32.md) | `AlphaBlend`, `TransparentBlt` and `GradientFill`: answers, arithmetic, dithers, where SE is not followed, speed (`w32/msimg32/msimg32.c`) |
| [cleanroom/raster-fonts.md](raster-fonts.md) | Raster fonts: which size is taken and how it is enlarged, made up bold and italic, metrics, widths, underlines, justification (`w32/gdi32/font.c`, `enlarge.c`, `draw/text.inc`) |
| [cleanroom/rotated-text.md](rotated-text.md) | Rotated text: which fonts turn, the matrix, places, background, lines, alignment, `TA_UPDATECP`, mapping modes (`w32/gdi32/ttf.c`, `draw/text.inc`) |
| [cleanroom/text-mapping.md](text-mapping.md) | Text in mapping modes and scaled metafiles: the modes' extents, metrics and steps in logical units, text records, the font of a played metafile, characters left of their origin (`w32/gdi32/obj.c`, `draw/text.inc`, `ttf.c`, `meta.c`) |
| [cleanroom/large-text.md](large-text.md) | Characters above 255 pixels, TrueType and raster: sizes, background, when TrueType takes over, how they are drawn in little memory (`w32/gdi32/ttlarge.inc`, `ttf.c`, `enlarge.c`, `font.c`, `draw/text.inc`) |
| [cleanroom/metafile-dc.md](metafile-dc.md) | Metafile DCs and records, the original description across conversion, `SetBoundsRect`, `DeleteDC` and `ReleaseDC` of window DCs, colours on monochrome pictures (`w32/gdi32/meta.c`, `obj.c`, `pen.c`, `draw.c`, `draw/`) |
| [cleanroom/paths.md](paths.md) | GDI paths and widened pens, text in a path, regions, clipping, the visible area of memory and metafile DCs, what the brush functions take, the pixels of a stretched monochrome bitmap (`w32/gdi32/path.c`, `widen.c`, `region.c`, `obj.c`, `draw/blit.inc`) |
| [cleanroom/fot.md](fot.md) | `.FOT` files: the module `CreateScalableFontResource` writes and `AddFontResource` reads (`w32/gdi32/fot.c`) |
| [cleanroom/inverting.md](inverting.md) | The dots and colours of `DrawFocusRect`, frames one unit wide, empty or mirrored, the colours in which controls draw it (`w32/gdi32/draw.c`, `draw/shapes.inc`, `w32/user32/draw.c`) |
| [cleanroom/colours.md](colours.md) | Which pixel a colour becomes at 16 bits: rounding of pens, text, colour tables and pixels, one-bit bitmaps, what differs between display drivers (`w32/gdi32/draw.c`, `dib.c`, `draw/blit.inc`) |
| [cleanroom/dib-rows.md](dib-rows.md) | Which rows `SetDIBitsToDevice` and `SetDIBits` take of a DIB, where they go and what the calls answer (`w32/gdi32/dib.c`) |
| [cleanroom/palette-colours.md](palette-colours.md) | Colours on the 8-bit screen: which static colour an RGB colour takes, `PALETTEINDEX`/`PALETTERGB`, the 8×8 dither of solid brushes, where DirectDraw's palette goes (`w32/gdi32/draw.c`, `obj.c`, `w32/ddraw/hel.c`) |
| [cleanroom/propsheet.md](propsheet.md) | property sheets and wizards: the notifications and their order, focus and default button, keys, places, wizard 97 (`w32/comctl32/propsheet.c`) |
| [cleanroom/file-dialogs.md](file-dialogs.md) | the Open and Save As dialogs with a hook procedure or a template, in the style of Windows 3.1 and in the Explorer style (`w32/comdlg32/filedlg.c`, `olddlg.c`) |
| [cleanroom/color-font-dialogs.md](color-font-dialogs.md) | `ChooseColor` and `ChooseFont`: hook procedures, templates, fields, lists and results (`w32/comdlg32/color.c`, `fontdlg.c`) |
| [cleanroom/tabs.md](tabs.md) | the tab control: sizes, rows, scrolling, focus, drawing (`w32/comctl32/tab.c`) |
| [cleanroom/frame-controls.md](frame-controls.md) | `DrawFrameControl`: frames, title, scroll and menu signs, check boxes, radio buttons, the size grip (`w32/user32/frames.c`, `signs.h`) |
| [cleanroom/scroll-bars.md](scroll-bars.md) | Scroll bars: the lengths of arrows and thumb, their places, what the mouse finds, dragging the thumb, holding an arrow or the track, the states of `GetScrollBarInfo` (`w32/user32/scroll.c`) |
| [cleanroom/combo-boxes.md](combo-boxes.md) | How a combo box looks: the pressed button, the colours it asks for, borders (`w32/user32/combo.c`) |
| [cleanroom/glyph-outlines.md](glyph-outlines.md) | The points `GetGlyphOutline` and text in a path give for a TrueType character, and what its matrix does (`w32/gdi32/ttf.c`) |
| [cleanroom/justification.md](justification.md) | `SetTextJustification`: what each space gets, also with a negative value (`w32/gdi32/draw/text.inc`) |
| [cleanroom/imagelist-stream.md](imagelist-stream.md) | the stream `ImageList_Write` makes and `ImageList_Read` takes back (`w32/comctl32/imagelist.c`) |
