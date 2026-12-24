# Scroll bars

Where the arrows and the thumb of a scroll bar are on Windows 98 SE. The rules were found with `GetScrollBarInfo`, the pixels along the bar and
a press of the mouse at every place, for about 4000 bars: thicknesses from 1 to 50 pixels, lengths from 0 to 282, many ranges, pages
and positions, and three sizes of the system's bars. They are the same for a SCROLLBAR control and for a window's own bar, upright or lying.
`geometry` of `w32/user32/scroll.c` follows them, and GUITEST check 284
([scrollbar.c](../../tests/guitest/scrollbar.c), [how to run it](../testing/win32.md#scroll-bars)) keeps them.

## Sizes

- **An arrow button** is `SM_CYVSCROLL` (upright) or `SM_CXHSCROLL` (lying) long, however thick the bar is. A bar shorter than two of them is
  shared by both: each gets half of its length, rounded down, and a pixel left between them is track. The sign keeps its square in the
  middle of the button ([frame controls](frame-controls.md)).
- **The thumb without a page** (`nPage` 0) is `SM_CYVTHUMB` or `SM_CXHTHUMB` long, also when the range is a single value.
- **The thumb with a page** is track × page / (max − min + 1) long, but at least half of that metric. A page larger than the range counts
  as the whole range, so the thumb fills the track.
- **Its place** in the track is (track − thumb) × (pos − min) / (max − min − (page − 1)), or at the start when nothing can scroll.
- Both divisions round to the nearest, halves up.

## When there is no thumb

- A thumb longer than the track is not drawn and not found by the mouse. The arrows stay enabled. `GetScrollBarInfo` gives its
  computed place all the same, even before the start of the bar.
- With both arrows disabled (`ESB_DISABLE_BOTH`, or a control whose window is disabled) the bar has no thumb and nothing in it takes the
  mouse. With one arrow disabled only that arrow is grey and dead. A disabled window's own bars look as usual.

## The mouse

An arrow takes the mouse in its button, the track pages on both sides of the thumb, and the thumb is dragged. A thumb that fills
the track takes nothing. While it is dragged, the position is the one nearest to the thumb's place.

## The states of GetScrollBarInfo

| `rgstate` | Unavailable | Invisible |
|---|---|---|
| 0 the bar | the first arrow is disabled | the bar is not shown |
| 1 the first arrow | it is disabled | |
| 2 the track before the thumb | the first arrow is disabled | the thumb is at the start of the track |
| 3 the thumb | | never, even when it is not drawn |
| 4 the track after the thumb | the last arrow is disabled | the thumb ends at the end of the track |
| 5 the last arrow | it is disabled | |

## What differs on win98rw

- For a thumb that does not fit and is not at the start, Windows 98 mostly gives places thousands of pixels away. win98rw gives the
  one the formula above has.
- A press on the thumb sends `SB_THUMBTRACK` with the old position at once on Windows 98; win98rw sends it when the thumb moves.
- A thumb dragged far away from the bar goes back to where it was on Windows 98. On win98rw it stays at the end.
- Buttons of 8 pixels or less, or in a bar 1 pixel thick, differ in a few pixels.
