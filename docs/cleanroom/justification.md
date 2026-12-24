# Justified text

What `SetTextJustification(dc, extra, breaks)` does on Windows 98 SE: extents, places and pixels, measured with positive and negative extras, 1 to 8 breaks,
several texts, `SetTextCharacterExtra`, turned, large, bold and italic text, and a raster font. `share` and `justify` of `w32/gdi32/draw/text.inc`
follow it, and [ROTPRB](../testing/display.md#comparing-rotated-text-with-windows-98) keeps 480 cases (`just*`).

## What a space gets

- **TrueType:** the first k spaces together get k · extra / breaks, rounded, a half towards 0. Spaces after the last break go on getting their share.
- **The count goes on from call to call.** What rounding left over is not lost at the end of a text: the next `GetTextExtentPoint32`, `GetTextExtentExPoint`
  or `TextOut` goes on with it, until `SetTextJustification` is called. So the same text can be a pixel wider the second time.
  A text drawn in made up bold counts its spaces twice.
- **A raster font** has no such memory. A positive extra is shared the same way. Of a negative one, with q = ⌊extra / breaks⌋ and r what is left of the division,
  k spaces get k · q + max(0, ⌈k · r / breaks − 1.5⌉).

## Spaces squeezed away

- **TrueType:** a space is never less than 0 wide, with its share and the extra of `SetTextCharacterExtra` (made up bold: 1). Only the step of the last character counts
  as it is, for where the [background](rotated-text.md#characters-pushed-together) ends.
- **A raster font** does go back. What lies left of the start of the text is not seen.
- **The extent**, and how far `TA_UPDATECP` moves, is where the character ends that ends last, each at least as wide as it is by nature.
- **The cut on the right** of [characters pushed together](rotated-text.md#characters-pushed-together) is
  (n + 1) · (`tmMaxCharWidth` + character extra) + extra here, with the whole extra, also for a text without spaces.

## `GetTextExtentExPoint`

Every beginning of the text is measured as a text of its own, and each moves the count on. When all characters fit, the size is that of the last one;
otherwise the whole text is measured once more.

## What differs on win98rw

- 0 breaks turn justification off. On SE a program that then measures text stops with a fault.
- Negative breaks are not followed: they turn it off. SE moves by a pixel more than the share.
- In made up bold with spaces squeezed away the extent can be a pixel less than on SE.
- With a positive extra the made-up raster font of the probe gets the share after every character on SE, and only after spaces here.
