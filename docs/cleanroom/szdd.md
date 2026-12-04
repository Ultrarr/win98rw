# SZDD compressed files

Files compressed by `COMPRESS.EXE` of MS-DOS and the Windows SDKs, as
found on Windows 95/98 driver disks (`VMM32.VX_`, `546X.DR_`). Written from
the public descriptions of the format (the file format notes that
circulate with `EXPAND` replacements and archive tools); no Microsoft
code was looked at. Used by `tools/drvinst/szdd.c` (expansion) and
`scripts/mkszdd.py` (compression, for the test).

## Name

With `COMPRESS /R` the last letter of the name is replaced by `_`:
`FOO.DRV` becomes `FOO.DR_`; a two-letter extension gets `_` added
(`FOO.DL` to `FOO.DL_`); a name without extension gets `._`. The header
keeps the letter that was replaced (or 0).

## Header (14 bytes)

| Offset | Size | |
|---|---|---|
| 0 | 8 | `53 5A 44 44 88 F0 27 33` ("SZDD" and four fixed bytes) |
| 8 | 1 | compression mode, `41h` ('A') |
| 9 | 1 | the replaced last letter of the name |
| 10 | 4 | size of the expanded file, little endian |

## Data

LZSS with a 4096-byte ring buffer filled with spaces (20h) at the start;
the write position starts at 4096 - 16 (FF0h). The data is a series of
groups: a flag byte, then eight items, one per bit of the flag byte from
the lowest:

- bit 1: one literal byte; it is output and written to the buffer at the
  write position, which moves on by one (modulo 4096).
- bit 0: two bytes `a`, `b`: a match of `(b & 0Fh) + 3` bytes (3 to 18) at
  buffer position `a | (b & F0h) << 4`. The bytes are copied one at a
  time, each output and written at the write position, so a match may
  overlap the bytes it produces.

The last group may stop early; expansion ends when the header's size is
reached. A file is damaged when the data ends before that.
