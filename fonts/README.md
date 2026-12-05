# Screen fonts

The `.bdf` files here are cut from the **Terminus Font** 4.48 by Dimitar
Toshkov Zhekov (`ter-u16n`, `ter-u16b` and `ter-u12n`, Unicode builds), kept
to the characters of the code pages we have (`tools/bdfsubset.py`). They are
under the SIL Open Font License 1.1: see `OFL.txt`. The rest of win98rw is
GPL; the fonts and the `.FON` files made from them stay under the OFL.

`tools/mkfon.py` turns them into the Windows raster font files GDI32 loads
(`build/SYS<code page>.FON`, `build/OEM<code page>.FON`):

| File | Face | Size | From |
|------|------|------|------|
| SYS1251.FON, SYS1252.FON | W98RW System | 8x16 bold | ter-u16b |
| | W98RW Fixed | 8x16 | ter-u16n |
| | W98RW Sans | 13 high, proportional | ter-u12n, narrowed |
| | W98RW Small | 6x12 | ter-u12n |
| OEM866.FON, OEM437.FON | W98RW Terminal | 8x16, 6x12 | ter-u16n, ter-u12n |

The faces have names of their own (the OFL keeps "Terminus Font" for the
original). GDI32 answers the usual Windows names with them: System,
Fixedsys, Courier, Terminal, Small Fonts, and MS Sans Serif, MS Shell
Dlg, Arial and Tahoma with W98RW Sans (`w32/gdi32/font.c`).

With TrueType on (the default on the system disk, [docs/NLS.md](../docs/NLS.md#truetype)),
the system's faces are the Liberation fonts instead, and these raster
fonts remain for Terminal, Fixedsys, Small Fonts and when TrueType is
off. `TTFONTS.INF` lists the Liberation fonts in the registry's Fonts
key; the fonts themselves are fetched by `scripts/ttfonts.sh` and not
kept here.

W98RW Sans stands in for MS Sans Serif 8 in dialogs. `mkfon.py` makes it
from the 6x12 cells: each glyph keeps its ink plus one blank column,
five-column lowercase letters lose one repeated column (not m, w and
wide Cyrillic), and a blank row on top gives 13 pixels with an ascent of
11. Dialog base units come out 6x13, as with MS Sans Serif 8, so dialogs
keep their size while text takes less room than in a fixed 6-pixel font.

To remake the subsets from a full Terminus BDF:

    python3 tools/bdfsubset.py ter-u16n.bdf fonts/ter-u16n.bdf
