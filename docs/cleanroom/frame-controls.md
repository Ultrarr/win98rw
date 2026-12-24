# Frame controls

What `DrawFrameControl` of USER32 draws on Windows 98 SE, and with it title buttons, scroll bar arrows, check boxes and radio
buttons. The rules were found by letting the function draw into a 32-bit bitmap with a different value for every system colour: every kind, every
state and sizes from 0 to 109. `w32/user32/frames.c` follows them, and GUITEST check 283
([framectl.c](../../tests/guitest/framectl.c), [how to run it](../testing/win32.md#frame-controls)) keeps them.

## The call

- An empty or mirrored rectangle draws nothing and answers 0. Everything else answers 1, except a type other than 1 to 5: it
  is drawn as a push button with the state given, and answers 0.
- `DFCS_ADJUSTRECT` takes 2 pixels off each side for buttons with a frame (`DFC_CAPTION`, `DFC_SCROLL`, `DFCS_BUTTONPUSH`), whatever
  their state. The size grip, check boxes, radio buttons and menu signs leave the rectangle.
- `DFCS_TRANSPARENT` counts only for the up and down arrows of menus.

## Which sign

The low five bits of the state choose it. Bits not named here do not count.

| Type | Bits |
|---|---|
| `DFC_CAPTION` | the lowest two: 1 minimize, 2 maximize, 3 restore; with neither, 4 is help and 0 close |
| `DFC_SCROLL` | 8 the size grip; else the lowest two: up, down, left, right (so `DFCS_SCROLLCOMBOBOX`, 5, is down) |
| `DFC_BUTTON` | 16 a push button; else the lowest two: 1 the image of a radio button, 2 and 3 its mask; with neither, 4 is a radio button and 0 a check box, with 8 one of three states |
| `DFC_MENU` | 8 an up arrow, else 16 a down arrow; else 1 a check mark, else 2 a bullet, else the arrow of a submenu |
| `DFC_POPUPMENU` | 8 and 16 as above; else the signs of `DFC_CAPTION` |

## Buttons with a frame

The frame is `DrawEdge`'s: `EDGE_RAISED`, or `EDGE_SUNKEN` with `DFCS_PUSHED` or `DFCS_CHECKED`; `BF_SOFT` for all but `DFC_SCROLL`;
with `DFCS_MONO` `BF_MONO`, else with `DFCS_FLAT` `BF_FLAT`. Inside is `COLOR_BTNFACE`. With `DFCS_CHECKED` it is the *checked ground*: when
`COLOR_BTNHIGHLIGHT` is white, face and highlight in turn, pixel by pixel, the face where x + y in the DC is even; when it
is not white, the highlight alone.

The sign lies in the largest square in the middle of the rectangle (halves are rounded down), 2 pixels inside it, and its size depends on
that square only. It has the colour `COLOR_BTNTEXT`, with `DFCS_HOT` `COLOR_HOTLIGHT`. `DFCS_PUSHED` moves it by one pixel right and down.
With `DFCS_INACTIVE` it does not move and is drawn twice: in `COLOR_BTNHIGHLIGHT` one pixel right and down, then in `COLOR_BTNSHADOW`.

## Shapes

`n` is the side of the square without the border. The places and sizes of the signs for each `n` up to 32 are in
[signs.h](../../w32/user32/signs.h), as measured; they follow no simple formula. Larger ones are in proportion to 32.

- **Close**: two strokes, each row a run of the stroke's thickness that moves by one pixel; the lower half mirrors the upper one.
- **Minimize**: a bar. **Maximize**: a frame with a thicker top. **Restore**: two such frames of the same size, the back one farther right and
  up; where they overlap only the front one is drawn.
- **Help**: a picture for each size up to 13; above that strokes of a third of the width.
- **Arrows**: rows of 1, 3, 5... pixels.
- **Check mark**: columns of one height, going down by one pixel each, then up.

## Menu signs

Black on white, without a border, so `n` is the whole square; from a width of 12 on they are one pixel farther left. The states do not
count. The up and down arrows are different: `COLOR_BTNTEXT` on `COLOR_MENU`, not farther left, without a ground of their own with
`DFCS_TRANSPARENT`, and with `DFCS_INACTIVE` and `DFCS_HOT` as on a button.

## Size grip

The ground is `COLOR_BTNFACE` in the whole rectangle. In the lower right corner, in the largest square that fits, are three slanting lines, each dark
(`COLOR_BTNSHADOW`) towards the corner and light (`COLOR_BTNHIGHLIGHT`) on the other side. With `DFCS_FLAT` or `DFCS_MONO` the ground is
`COLOR_WINDOW` and the lines are `COLOR_WINDOWFRAME`. Other states do not count.

## Check boxes and radio buttons

Both lie in the middle square of side n and have two rings, each 1 pixel thick, 2 from n = 24 and 3 from n = 40:

| | upper left | lower right |
|---|---|---|
| outer ring | `COLOR_BTNSHADOW` | `COLOR_BTNHIGHLIGHT` |
| inner ring | `COLOR_3DDKSHADOW` | `COLOR_3DLIGHT` |

With `DFCS_MONO` the outer ring is `COLOR_WINDOWFRAME`, else with `DFCS_FLAT` `COLOR_BTNSHADOW`, and the inner one `COLOR_WINDOW`. Inside is `COLOR_WINDOW`, with
`DFCS_INACTIVE` or `DFCS_PUSHED` `COLOR_BTNFACE`. The mark is `COLOR_WINDOWTEXT`, with `DFCS_HOT` `COLOR_HOTLIGHT`, with `DFCS_INACTIVE` `COLOR_BTNSHADOW`.

- A box of three states that is checked has the mark in `COLOR_BTNSHADOW`, and the checked ground unless it is inactive or pushed.
- A radio button is a disc of an even size, with a disc of 4 pixels or more as its mark. What is outside it stays as it was.
- The image of a radio button is one on black. The mask is a black disc on white; a mark is drawn on it in its usual colour.

## In windows

The BUTTON control draws its boxes 13 pixels wide at the left edge of the window: `DFCS_INACTIVE` when it is disabled, `DFCS_PUSHED` while
it is held, `DFCS_BUTTON3STATE` for the third state. The buttons of title bars and scroll bars have the signs above, by the size of the button.

## What differs on win98rw

- **Sizes.** The pictures are the same for squares of 11 to 36 pixels for title buttons (8 to 17 for help), 9 to 35 for scroll buttons, 6 to 35 for
  the size grip, 9 to 19 for check boxes, 12, 13 and 16 for radio buttons, 4 to 32 for `DFC_MENU` signs, 7 to 32 for `DFC_POPUPMENU` ones
  (help to 13), and push buttons of any size. At others a few pixels
  differ. Windows 98 has small faults there that are not copied: gaps between the rings of a check box from 20 pixels on, radio buttons whose
  sides are not alike.
- A box of three states that is checked and not square: Windows 98 also fills part of the ground beside it. win98rw does not.
- The size grip is at most 64 pixels large.
- Rectangles of up to 4 pixels: Windows 98 answers 0 for buttons with a frame and leaves out parts of the frame. win98rw draws the
  frame and answers 1.
- A BUTTON control that is disabled and pushed by `BM_SETSTATE` at once shows no mark on Windows 98. win98rw shows it.
- Scroll bars: the arrow buttons of a scroll bar control are `SM_CXHSCROLL` long on Windows 98 however thick it is, on win98rw as long as it is
  thick. And with a white `COLOR_BTNHIGHLIGHT` its track has the checked ground even when `COLOR_SCROLLBAR` differs from
  the face; win98rw takes `COLOR_SCROLLBAR` then.
