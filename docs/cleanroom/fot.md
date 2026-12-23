# .FOT files

[Clean-room index](README.md)

A `.FOT` file gives a TrueType font to `AddFontResource`, as programs for
Windows 3.1 and 9x do. `CreateScalableFontResource` makes it.
`w32/gdi32/fot.c` is written from this page.

## How it was measured

APIPROBE's group `fot` ([how to run it](../testing/win32.md#less-common-exports))
had Windows 98 SE make files for Arial with and without a path, and
hidden, and logged their bytes. A `.FOT` file is data: it has no code
besides the DOS program's five bytes that end it.

## The file

It is a 16-bit resource module (NE) with no segments; 1306 bytes for
Arial. All numbers are little-endian.

| Offset | What |
|---|---|
| 0 | DOS header of 40h bytes, then a program that returns 1 (INT 21h, AX=4C01h) |
| 80h | NE header: flags 8000h (a library), target Windows, version 3.0 |
| C0h | resource table: offsets count 16 bytes; type 8007h (`FONTDIR`), named `FONTDIR`; type 80CCh, number 1 |
| after it | resident name: the font file's name without its extension, in capitals; non-resident name: `FONTRES:` and the family |
| 400h | resource 00CCh, 80h bytes: the name of the `.TTF` file, closed by zero |
| 480h | `FONTDIR`: the number of fonts (1), the number of this one, then its `FONTINFO` |

The `FONTINFO` structure is that of a version 2.00 `.FNT` file, in the
font's own units:

- `dfType` 4003h, and 80h more for a hidden font;
- `dfPoints` the units per em, 72 for both resolutions;
- `dfAscent`, `dfInternalLeading`, `dfExternalLeading`, `dfPixHeight`,
  `dfAvgWidth`, `dfMaxWidth`, `dfWeight`, `dfItalic` from the font;
- characters 1Fh to FFh, default 1, break 2 (relative to the first).

An empty device name, the family, the full name and the style follow it.

## The calls

- With a path argument the file keeps the font's name as it was given;
  without one, the name with its folder.
- A `.FOT` file that exists already is not written over: the call fails
  with error 0. A file that is not a font fails with error 0 as well. A
  missing font fails with its file error.
- `AddFontResource` looks for a name without a folder next to the `.FOT`
  file, in `C:\WINDOWS\FONTS` and in the system directory (our choice of
  order), and returns 1.
- `RemoveFontResource` takes the `.FOT` file's name.

Not copied: SE fills the size and copyright fields of `FONTINFO` with
values of its own. Ours leaves the copyright empty.
