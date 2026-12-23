# Property sheets and wizards, as Windows 98 shows them

What `PropertySheet` does on Windows 98 SE (COMCTL32 5.80): which messages
the pages get and when, who has the focus, which button is the default one,
and where everything stands. `w32/comctl32/propsheet.c` is written from it.

## How it was measured

`tools/sheetprb/sheetprb.c` (SHEETPRB.EXE) shows sheets and wizards, presses
their buttons and keys, and prints every notification, callback, window
position and default button. It ran on Windows 98 SE (the QuickInstall image
of the [bench method](../BENCH.md)) in QEMU at 640×480 with small fonts.
[How to run it](../testing/win32.md#property-sheets-and-wizards).

## Opening

1. `PSPCB_ADDREF` to each page's callback, except pages of the oldest
   structure size. Then `PSCB_PRECREATE` with the dialog template, in a buffer
   of at least twice its size.
2. The dialog is made hidden. The owner of a modal sheet is disabled before that.
3. `PSCB_INITIALIZED`: the caption is set (a wizard's is empty), but there is no page yet and
   nothing has its size.
4. The sheet gets its size and place. The first page is made: `PSPCB_CREATE`,
   `WM_INITDIALOG`, both with nothing visible.
5. `PSN_SETACTIVE` while the page is hidden. A wizard then takes the page's
   title as its caption. The page is shown and the focus set.
6. The `PSP_PREMATURE` pages are made, and the sheet is shown.

No pages gives -1. `nStartPage` out of range means the first page.
`pStartPage` is compared with the titles, an integer is a string resource. If the
first page cannot be made, a modal sheet returns 0 and is never seen. A
modeless one is shown without a page.

A page's window has `WS_CHILD | WS_TABSTOP | DS_CONTROL | DS_3DLOOK` and no
frame, whatever its template says.

## Changing the page

`PSN_KILLACTIVE` to the old page, which may refuse. The new page is made if
needed and gets `PSN_SETACTIVE`. It is shown, the old one is hidden,
and the focus is set. This is the same for a tab, `PSM_SETCURSEL`, keys and
the wizard's buttons. It also happens when the new page is the old one.

- `PSN_SETACTIVE` answered with -1 passes the page over: upwards, or
  downwards after Back and Ctrl+PgUp. Any other number is the id of the page to go to.
- The id of a page is its template's resource number, or with `PSP_DLGINDIRECT` the address of
  the template in memory (MFC uses that one). `PSM_IDTOINDEX` and `PSM_SETCURSELID` take both.
  `PSM_INDEXTOID` gives 0 for a template in memory, and for one with a name, which cannot be found by id.
- The tab is selected before the new page is made: at `WM_INITDIALOG` `TCM_GETCURSEL` already gives the new page
  (MFC's `GetActiveIndex` asks that way).
- Past the last page the old one gets `PSN_SETACTIVE` again and stays.
  Downwards the first page is shown even if it gives -1.
- A page that cannot be made leaves the sheet. The old one gets
  `PSN_SETACTIVE` again. If it was the first page, the one that is now first is shown.
- `PSM_SETCURSEL` returns 1 also then, and 0 if the old page refuses or the index
  is out of range. A bad handle is ignored and the index counts.
  `PSM_SETCURSELID` with an unknown id does nothing.

## The focus

- If the page has a control with `WS_TABSTOP`, it gets
  `PSN_QUERYINITIALFOCUS` with that control in `lParam` and may answer with another one.
  The text of an EDIT control is selected.
- If it has none there is no notification, and the focus goes to the tabs, in a wizard to the
  default button.
- Tabs that have the focus keep it, without a notification. A click on a tab
  that is not selected does not give the tabs the focus.
- After that OK is the default button of a sheet.

## Keys

`PSM_ISDIALOGMESSAGE` and the modal loop take Ctrl+Tab and Ctrl+PgDn, and with Shift
or Ctrl+PgUp the other way. A sheet goes round. A wizard does it
only while the button is shown and enabled, and asks the page as the button does.
Every other key message, up and down, goes to the page that has the focus as
`PSN_TRANSLATEACCELERATOR`, with the `MSG` in `lParam`.
`PSNRET_MESSAGEHANDLED` ends it there.

## OK, Apply, Cancel

- OK and Apply: `PSN_KILLACTIVE` to the current page, then `PSN_APPLY` to the
  pages made so far, in their order, with `lParam` 1 for OK and 0 for Apply.
  `PSNRET_INVALID` goes to that page without another `PSN_KILLACTIVE`.
  `PSNRET_INVALID_NOCHANGEPAGE` only stops.
- After OK the same pages get notification -211 with `lParam` 1, the last page first.
- After Apply the button is disabled and the current page gets `PSN_SETACTIVE`.
- `PSM_CHANGED` counts per page: Apply stays enabled until every page has
  taken it back.
- Cancel, Esc and the close button: `PSN_QUERYCANCEL` to the current page, then `PSN_RESET`
  with `lParam` 0 to all. `PSM_CANCELTOCLOSE` disables Cancel and, in a sheet,
  renames OK. The close button still works.
- The result (`PSM_GETRESULT`) is 1 after OK, or after Apply and Cancel, or 2 and 3 after
  `PSM_RESTARTWINDOWS` and `PSM_REBOOTSYSTEM`. Without an Apply Cancel gives 0 in any case.
- A closed modeless sheet stays until its program destroys it.
  `PSM_GETCURRENTPAGEHWND` is then `NULL`.
- `PSM_PRESSBUTTON` works on hidden and disabled buttons too. OK and Apply do nothing
  in a wizard.
- Help is shown with `PSH_HASHELP` or a page with `PSP_HASHELP`, and enabled
  on pages that have `PSP_HASHELP`.

## Wizard buttons

- `PSN_WIZNEXT` and `PSN_WIZBACK`: -1 stays, another number is the id of the page to go
  to, an unknown one stays. Back on the first page only asks. `PSN_WIZFINISH` refuses with
  anything but 0. There is no `PSN_KILLACTIVE` or `PSN_APPLY` at the end.
- `PSM_SETWIZBUTTONS` enables Back and Next by their bits. With one of the two
  Finish bits Finish takes Next's place, otherwise Next comes back. With
  `PSH_WIZARDHASFINISH` both are always shown.
- `PSM_SETFINISHTEXT` hides Back and Next and shows Finish. Back stays hidden.
- After both the default button is the first of Next, Finish, Back and Cancel that is shown and
  enabled. A focus outside the page goes to it.
- Back and Next make themselves the default button before they ask the page. It
  shows once the page has changed. Keys do not do this.

## Pages added and removed

- `PSM_ADDPAGE` makes a `PSP_PREMATURE` page at once and returns 0 if it
  cannot. `PSM_INSERTPAGE` takes an index or the page to insert after.
  The sheet keeps its size until `PSM_RECALCPAGESIZES`.
- `PSM_REMOVEPAGE` of the current page changes to the one before. The first page
  is not asked.
- At the end the windows are destroyed, then the callbacks get `PSPCB_RELEASE`, the last page first.

## Places

Dialog units are rounded to the nearest pixel. In pixels with small fonts:

| | Sheet | Wizard |
|---|---|---|
| Page | the largest, at least 212×114 units | the largest, at least 276 units wide |
| Page starts at | 10, 29 with one row of tabs | 11, 11 |
| Around it | the tabs from 6, 7, 4 wider on each side | a line 12 below the page |
| Buttons, 75×23 | 6 below the tabs, right-aligned, 6 apart | 14 below the line; Back and Next touch |
| Room below the buttons | 7 | 10 |

In a sheet a hidden button takes no room. In a wizard Help's room of 86 is dropped.

`PSH_WIZARD_LITE` puts the page at 0, 0 over the whole width, with the line right below.
A wizard 97 has a header of 58 pixels and a line under it on its inner pages, which start
at 11, 69. A `PSP_HIDEHEADER` page covers the whole width down to the
line above the buttons. If there are only such pages, the largest gives the height, at least 86.

With a parent the sheet stands 16 pixels right of and below its corner, otherwise
where the system puts the next window. It is kept on the screen, 4
pixels above the end of the work area.

## The wizard 97 pictures

There are two flags: 2000h of Internet Explorer 4's headers and 1000000h of later ones.

| | 2000h | 1000000h |
|---|---|---|
| Watermark, `PSP_HIDEHEADER` pages | tiled; texts of the page without a ground | at 0, 0, the rest in the window colour; texts on that colour |
| Header picture | tiled over the header | 5 from the right and top, the rest in the window colour |
| No pictures | the button colour | the button colour |

The title is bold at 22, 10, the subtitle at 44, 25.

## Tab control

What the sheet needs of it, for the usual padding:

- A row is as high as the font and 5, or the icons and 3. Buttons are 3 higher and
  their rows 3 apart.
- `TCM_ADJUSTRECT`: 4 pixels from the sides and the bottom, and 2 below the last row (4
  with `TCS_BUTTONS`). Without tabs the top is 4 too.
- A tab is at least as wide as 6 average letters and the padding.

## What differs on win98rw

- During the `PSN_SETACTIVE` after Apply SE has no current page. Removing page 0 as the current one
  after Apply, SE also sends it `PSN_KILLACTIVE`.
- `PSM_SETHEADERTITLE` erases the old text. SE writes over it.
- SE sends no second `PSN_SETACTIVE` when `PSPCB_CREATE` refuses a page.
- `PSM_HWNDTOINDEX` of `NULL` is -1, on SE the first page not yet made.
- Texts have other widths, so tabs do too.
