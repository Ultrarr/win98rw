# How a combo box looks

What a combo box draws on Windows 98 SE, found by reading every pixel of the three kinds (`CBS_SIMPLE`, `CBS_DROPDOWN`,
`CBS_DROPDOWNLIST`) at rest, with the focus, disabled, dropped, and with the button pressed and the mouse on and off it, in several widths,
item heights and fonts, with and without borders, at 8 and 16 bits a pixel, with a different value for every system colour. What a program hears is in
[List boxes and combo boxes](../testing/win32.md#list-boxes-and-combo-boxes). `w32/user32/combo.c` follows the rules, and GUITEST check 294
([combolook.c](../../tests/guitest/combolook.c), [how to run it](../testing/win32.md#how-a-combo-box-looks)) keeps them.

## The button

- It is the arrow button of a [scroll bar](scroll-bars.md#what-is-drawn), raised, with the sign that points down. A disabled combo box has
  the grey sign.
- **Pressed it is flat:** a border of one pixel in `COLOR_BTNSHADOW`, `COLOR_BTNFACE` inside, the sign one pixel farther right and down.
- **It follows the mouse:** after the press the button looks pressed only while the mouse is on it. It is raised when the mouse leaves it and pressed again
  when the mouse comes back. The list stays open. In the list, the mouse is the list's and the button stays raised.
- `GetComboBoxInfo` gives `STATE_SYSTEM_PRESSED` in `stateButton` just while the button is drawn so.

## Colours

- The parent is asked with `WM_CTLCOLOREDIT` for all three kinds, also for `CBS_DROPDOWNLIST`, and with `WM_CTLCOLORSTATIC` when the combo box is
  disabled. So a disabled one has the face colour. The colour is also that of the ring of one pixel between the border and the text.
- The list asks with `WM_CTLCOLORLISTBOX`, as any list box does.

## The border and the space below

- The sunken edge is the combo box's own. `WS_BORDER`, `WS_EX_CLIENTEDGE` and `WS_EX_WINDOWEDGE` are taken off when the window is made, so nothing
  is drawn twice and the client area is the whole window.
- `CBS_SIMPLE`: what the list leaves free at the bottom, because it shows whole items only, is not painted. The parent shows there.

## What differs on win98rw

- A combo box narrower than about 22 pixels, where the button has no room, looks different.
- `WS_EX_STATICEDGE` and `WS_EX_DLGMODALFRAME`: SE places the parts by the size of the window, win98rw by the client area.
- `CB_SETITEMHEIGHT` for the items of a `CBS_SIMPLE` one makes its list shorter on SE, so that whole items fit again.
- SE paints some parts more than once when the list opens, and may leave a trace of the caret.
