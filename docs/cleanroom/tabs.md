# Tab control

How `SysTabControl32` of COMCTL32 places, scrolls and draws its tabs on Windows 98 SE. The rules were
found by asking the control itself: rectangles, answers to messages and screenshots, for every style, with and without pictures,
paddings, sizes and fonts. `w32/comctl32/tab.c` follows them, and GUITEST check 282
([tabsizes.c](../../tests/guitest/tabsizes.c), [how to run it](../testing/win32.md#the-tab-control)) keeps them.

*Along* means along the row of tabs, and *end* is the window's size in that direction: horizontal, or vertical with `TCS_VERTICAL`.
*Padding* is that of `TCM_SETPADDING`, 6 and 3 at first.

## Styles

- `TCS_VERTICAL` and `TCS_SCROLLOPPOSITE` add `TCS_MULTILINE` when the window is made, and `TCS_SCROLLOPPOSITE` takes
  `TCS_BUTTONS` away.
- `TCS_FLATBUTTONS` starts with `TCS_EX_FLATSEPARATORS`.

## Size of a tab

- **Height.** The larger of the font's height and 2, and the picture's height; then 2 × padding − 3, but at least 1. Buttons are 3
  higher. A height given with `TCM_SETITEMSIZE` is used as it is.
- **Width.** The text without its ampersands, and twice the padding. With an image list and an image, the picture and the
  padding once more. Not less than `TCM_SETMINTABWIDTH`, or by default 6 average letters and twice the padding. With
  `TCS_FIXEDWIDTH`, what `TCM_SETITEMSIZE` gave, 96 at first.
- `TCM_SETITEMSIZE` with an image list makes the width at least the picture's and 4. It answers the old width and height, 0 for a
  height never given.
- `TCM_SETMINTABWIDTH` answers the old width, the default one if there was none.

The height and the default least width are made again only by a new image list, a font other than the present one, `TCM_SETITEMSIZE`
with another size, `TCM_SETMINTABWIDTH`, and `TCM_SETITEM` with a text (with an image if there is a list), the last not with
`TCS_FIXEDWIDTH`. The widths are made again by these and when tabs come and go or the window changes its size. So a new padding shows
only after one of them. In rows it counts at once if it is set directly after a tab was added (for the widths) or after a
new image list (for all of it).

## Rows

The first tab starts at 2, with `TCS_MULTILINE` and `TCS_BUTTONS` at 0. Buttons are 3 apart, flat ones 10.

1. A tab that would reach beyond end − 3 starts a new row. One too long for any row stays where it is.
2. Unless `TCS_FIXEDWIDTH` or `TCS_RAGGEDRIGHT`: the last row, if it is shorter than the one before by more than an eighth of a
   row, takes that one's last tab. Then the row before takes one from the row before it if it fits, and so on, each time one row further
   up. The first tab that cannot move ends all of this; a row keeps at least one tab.
3. With the same exception, the tabs of each row grow until the row ends at end − 2. Each gets the same, the first ones one pixel more.

Rows of tabs lie next to each other from pixel 2, rows of buttons 3 apart from pixel 0. The row with the selected tab moves next to
the page and those beyond it move up by one. Rows of buttons stay.

With `TCS_SCROLLOPPOSITE` the rows from the selected one on are at the tabs' side, the ones before it at the other side, from its edge.

`TCM_GETROWCOUNT` is 0 without tabs.

## Display area

`TCM_ADJUSTRECT` takes 4 pixels off each side, and at the tabs' side the rows and 2 + 2. With `TCS_SCROLLOPPOSITE` the rows at the other
side are added there. With `TCS_BUTTONS` it is the bottom of the last button and 4, wherever the buttons are: right only for
buttons at the top.

## A row that does not fit

- When the last tab reaches beyond end − 2, an up-down control comes up at the right end, twice as wide as high, its height that of the font
  and 4. It is a child with `UDS_HORZ` and the number 1, without a buddy. It ends level with tabs at the top and starts level with
  tabs at the bottom.
- Its position is the number of the first tab in sight, its range ends at the first tab from which all the rest fit. The control hears it
  through `WM_HSCROLL` with `SB_THUMBPOSITION`; other codes do nothing.
- Selecting a tab, or giving a button the focus, brings it into sight: one before the first becomes the first; one behind the
  arrows moves the row on, a tab at a time, until it is clear of them.
- A tab added or removed before the first one in sight leaves that one first. When all tabs fit again the arrows go and the row returns to its start.

## Focus of buttons

`TCM_GETCURFOCUS` is the selected button until `TCM_SETCURFOCUS` or a key puts the focus somewhere. From then on it is that number,
whatever is selected, added or removed, until the control loses the keyboard. Numbers below zero and beyond the last do nothing.
`TCN_FOCUSCHANGE` is sent to the owner of a top-level tab control too, which hears of nothing else.

A tab added while none is selected becomes the selected one.

## Picture and text

- The picture starts at the padding, the text after it and once more the padding. Where a row was filled, both move by half of what each tab grew.
- With `TCS_FIXEDWIDTH` both are in the middle, but not before pixel 2. `TCS_FORCEICONLEFT` leaves the picture at the padding and puts the
  text in the middle of the rest; `TCS_FORCELABELLEFT` leaves both at the start.
- `TCM_HITTEST` answers `TCHT_ONITEMLABEL` and `TCHT_ONITEMICON` between these borders, not on them, and `TCHT_ONITEM` elsewhere and
  always with `TCS_OWNERDRAWFIXED`. Only x counts. For tabs at the side it is compared with places that are vertical, so the answer
  makes no sense there. At the bottom and at the right a tab is hit one pixel further out than its rectangle.

## Drawing

- The label of tabs at the left runs upwards, at the right downwards, drawn with the control's font at 90 or 270 degrees.
  Its ampersands count and are drawn, nothing is underlined, and a disabled control's label looks like any other.
- Across a tab at the side, with r the room that the font's height or the picture leaves, both stand ⌊r/2⌋ + 1 from the outer edge. In a
  button it is ⌊(r − 1)/2⌋, or ⌊r/2⌋ for r below 6, and one more while it is pressed or selected.
- The selected tab is 2 pixels larger along the row and towards the outside, and covers the edge of the page.
- A selected button has a background of face and highlight in turn, pixel by pixel. Flat buttons have an edge only when selected, and an
  etched line 5 pixels after each.

## What differs on win98rw

- Adding a button that does not fit to a row with `TCS_FIXEDWIDTH` and `TCS_BUTTONS` brings up no arrows on SE until something else changes.
  Here they come at once.
- For a font that has bitmaps only, SE takes a TrueType one at the side. Here the control draws the text upright with
  its own font and turns the picture, also for the faces that [stay upright](rotated-text.md) as they stand in for a raster font.
- In a tab that is a pixel larger than the font, SE puts the text one pixel further from the edge at the left.
- With `WM_SETFONT` before and `TCM_SETPADDING` after it, but no tabs yet, SE uses the new vertical padding. Here it waits for
  the next time the tabs are measured.
