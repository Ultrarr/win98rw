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

## What is drawn

Found by reading every pixel of controls and windows' own bars, at rest and at each message of a press, with a different value for every system
colour, at 8 and 16 bits a pixel.

- **An arrow button** has the raised edge and the sign of `DrawFrameControl` ([frame controls](frame-controls.md)). A disabled one has
  the grey sign with the light one behind it.
- **A pressed arrow button is flat:** a border of one pixel in `COLOR_BTNSHADOW`, `COLOR_BTNFACE` inside, and the sign one pixel farther right and
  down. This is not what `DrawFrameControl` draws with `DFCS_PUSHED`, which is a sunken edge.
- **The thumb** is a raised button without a sign. It looks the same while it is dragged.
- **The track** is `COLOR_BTNFACE` and `COLOR_BTNHIGHLIGHT` in turn, pixel by pixel, the face where x + y is even, counted from the corner of the
  control or, for a window's own bar, of the window. `COLOR_SCROLLBAR` counts only when it is the same colour as the highlight: then
  the track is of that colour alone.
- **The pressed track**, on the side of the thumb where the mouse is, has its colours inverted. The other side stays. When the program moves the
  thumb meanwhile, the inverted part ends at the new place.
- While the mouse is away from the pressed part, everything looks as at rest.

## The mouse

An arrow takes the mouse in its button, the track pages on both sides of the thumb, and the thumb is dragged. A thumb that fills
the track takes nothing.

## Dragging the thumb

Found with moves of the mouse posted before the press, and checked with a moved mouse, for controls and windows' own bars of several
sizes; what the program does meanwhile was tried at each message.

1. A window's own bar is pressed: `DefWindowProc` sends `WM_SYSCOMMAND` with `SC_VSCROLL` + `HTVSCROLL` (0xF077) or `SC_HSCROLL` +
   `HTHSCROLL` (0xF086), and the drag is the answer to that. A program may take it for itself. The arrows and the track do the same.
2. The window (the control, or the window with the bar) gets the capture. The program hears `SB_THUMBTRACK` with the present position at
   once, before any move. Then the capture is taken once more (`WM_CAPTURECHANGED` with the window itself) and
   `EVENT_SYSTEM_SCROLLINGSTART` is emitted.
3. A loop reads the thread's messages. `WH_MSGFILTER` hooks see each with `MSGF_SCROLLBAR`. Any mouse message of the window moves the thumb, keys are
   dropped, and the rest is dispatched.
4. The thumb is where it was pressed plus the way of the mouse, kept in the track. `SB_THUMBTRACK` comes when the place in pixels has
   changed and gives another position than the last message; the thumb is drawn after it, at the mouse's place, also when the
   program sets another position, range or page.
5. **Far away** the thumb goes back to the pixel where the drag began, with one `SB_THUMBTRACK`. The position is that pixel's, so it can differ
   from the first by the rounding (300 of 1000 comes back as 303 on a track of 152 pixels). The mouse is near while it is in the bar's rectangle made larger on every side:
   - across the bar by twice the bar's thickness;
   - along the bar by twice the length of an arrow (`SM_CYVSCROLL` or `SM_CXHSCROLL`), whatever the length of the bar.

   Back in there, the thumb is at the mouse again.
6. The button goes up: that place counts as a move, then the capture is given back, `SB_THUMBPOSITION` comes with the last position (the first
   one when it was let go far away), the thumb is drawn at the position the program has set, and `SB_ENDSCROLL` and
   `EVENT_SYSTEM_SCROLLINGEND` follow.

`SIF_TRACKPOS` gives the last position of `SB_THUMBTRACK` until `SB_ENDSCROLL` has been answered. `GetScrollBarInfo` gives the thumb's place by
`nPos` all the time, not the dragged one.

`WM_CANCELMODE`, which disabling the window sends, ends the drag as step 6 does, with `nPos` in `SB_THUMBPOSITION`. When the
capture is released or taken by another window, the drag ends without a message, and the thumb stays drawn where it was.

The list of a combo box stays open after its bar has been dragged and has the capture again.

## Holding an arrow or the track

Found with a moved mouse and with posted messages, for controls and windows' own bars, at several double-click times and keyboard speeds;
what the program does meanwhile was tried at each message.

1. The capture is taken, `EVENT_SYSTEM_SCROLLINGSTART` is emitted, the part is drawn pressed with `EVENT_OBJECT_STATECHANGE` for it (1 and 5 the
   arrows, 2 and 4 the track before and after the thumb), and the program hears the first `SB_LINE*` or `SB_PAGE*`.
2. The message comes again after 4/5 of the double-click time (400 ms at 500), then every tenth of it (50 ms). The keyboard's speed has
   no part in this. The time runs from before the message, and messages that wait in the queue go first.
3. A loop reads the thread's messages as for the thumb: hooks see `MSGF_SCROLLBAR`, keys are dropped, the rest is dispatched.
4. **The mouse leaves the part:** it is drawn as not pressed, with `EVENT_OBJECT_STATECHANGE`. No message comes while the mouse is away,
   but the time goes on in the same steps. The border is exact: one pixel outside is away.
5. **The mouse comes back:** the part is pressed again, with the event, and **the program hears the message at once**. The time starts anew with
   the short step, even if the first, long one was not over. Only `WM_MOUSEMOVE` and `WM_LBUTTONDOWN` scroll so; another mouse message
   over the part only presses it again. A move inside the part does nothing.
6. The part is looked up in the bar as it is at that moment. When the thumb reaches the mouse, paging stops. When the mouse goes
   further on, past the thumb, it pages at once. The other side of the thumb does nothing.
7. The button goes up: the capture is given back, the part is drawn as not pressed, `SB_ENDSCROLL` comes, then `EVENT_SYSTEM_SCROLLINGEND`.

`WM_CANCELMODE`, which disabling a window or both arrows of a control sends, ends it as step 7 does. Hiding the control, another range or page, or disabling
only the pressed arrow does not end it. When the capture is released or taken by another window, win98rw ends it without a message.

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
- Windows 98 reads places in mouse messages that a program *posts* to a window whose own bar is dragged as counted from the window's corner, not from its client area.
  win98rw takes client coordinates, as they come from the mouse. With a real mouse both are the same.
- After another window has taken the capture during a drag, Windows 98 drags no window's own thumb in that program any more. win98rw does.
- Windows 98 ends and starts the capture anew in step 2 for WinEvents, too; win98rw emits `EVENT_SYSTEM_CAPTURESTART` once.
- `WM_CTLCOLORSCROLLBAR` is not sent to a control's parent.
- A program that releases the capture, or gives it to another window, while an arrow or the track is held: Windows 98 goes on scrolling for ever,
  also after the button is up, and later presses are dead. win98rw stops.
- The time in which a held arrow scrolls again is a system timer on Windows 98, so hooks see its `WM_SYSTIMER`. Here they do not.
- `SIF_TRACKPOS` while an arrow or the track is held is left over from an earlier drag on Windows 98. win98rw gives `nPos`.
- When a program *posts* the end of the press, Windows 98 shows the part pressed until `SB_ENDSCROLL` has been answered.
- When all of a bar is painted again while a part is held (`RedrawWindow` with the frame, `WM_PAINT`), Windows 98 loses track of what it shows: a pressed
  arrow is drawn raised, and a pressed track that is painted while the mouse is away comes out inverted, is normal when the mouse
  comes back and stays inverted after the button is up. win98rw always draws the present state.
- When a program disables one arrow of a control while a part is held, Windows 98 does not grey it until the next painting. win98rw does at once.
- `SetScrollInfo` of a `SCROLLBAR` control draws the track and the thumb on Windows 98; the arrows wait for `WM_PAINT`. win98rw draws them, too.
- Buttons of 8 pixels or less, or in a bar 1 pixel thick, differ in a few pixels.
