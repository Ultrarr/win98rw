# Metafile device contexts

[FORMATS](../../tests/guitest/formats.c) records a rectangle into an
enhanced metafile with an application name and a title. On Windows 98 SE
the recording DC reports `DT_RASDISPLAY` for `TECHNOLOGY`. Its initial
clip box covers the screen and (5,5) is visible, even though it starts
with a one-pixel bitmap. See also [clipping](paths.md).

The probe asks for the WMF size, calls `GetWinMetaFileBits` with
`MM_ANISOTROPIC`, then passes the result and the display DC to
`SetWinMetaFileBits`. Both names and the final empty string survive.
The result distinguishes the original EMF from a recording of just
the drawing commands. The WMF writer in `w32/gdi32/meta.c` stores the
EMF in comment records and the reader checks them before using it.
For a plain WMF the reader records its playback instead.

[GUITEST](../../tests/guitest/drawing.c) also checks a plain WMF
recorder, which reports `DT_METAFILE`, and the pixels of the converted
picture. The [comparison setup](../testing/win32.md#the-clipboard)
describes the standalone run.
