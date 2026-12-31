# Wine's conformance tests

Wine's test suite checks DLLs against what Windows does, test by test.
win98rw runs the tests for DirectDraw, Direct3D 1–7 (`ddraw`),
DirectSound (`dsound`), DirectSound's effect DMOs (`dsdmo`), Direct3D 8 (`d3d8`), Direct3D 9 (`d3d9`) and the
system DLLs `kernel32`, `user32`, `gdi32` and `comctl32`, and records how
far each gets, so a change that breaks something that worked
shows up in CI, and a change that fixes something shows up as "better".
The tests are Wine's source code (LGPL), fetched when they are built and
not kept in the repository; they are run as programs, so nothing of
Windows is looked into.

## Running them

```
make images
make winetest                    # or: scripts/winetest.sh [fetch|build|run]
```

`scripts/winetest.sh`:

- **fetch** downloads the test files of the Wine release it names
  (`wine-11.0`) into `build/wine/src` and checks them against
  `tests/wine/SHA256SUMS`, and clones that release's whole tree into
  `build/wine/tree`, checked against its commit. A new release means new
  sums, a new commit and new records.
- **build** compiles one program per DLL with MinGW, as Wine builds its
  tests: `DDRAW_T.EXE`, `DSOUND_T.EXE`, `DSDMO_T.EXE`, `D3D8_T.EXE`, `D3D9_T.EXE`, each
  with all the test files of its DLL and a generated test list. MinGW's
  headers stand in for Wine's: `tests/wine/compat.h` (forced in before
  every file) adds what they lack, `tests/wine/include/d3d9on12.h` the
  Direct3D 9 on 12 declarations, and `tests/wine/support.c` Wine's debug
  string helpers and the few functions newer than Windows 98 the tests
  import (`IsWow64Process`, `CoGetApartmentType`, `_strtoi64`,
  `_strtoui64`), looked up when they are called so that the programs load
  on Windows 98 too. The system DLLs' tests are built differently, see
  below. Then it makes `build/wine.img`, a disk (C:) with everything
  on `test.img`, the programs, `WINETEST.EXE` and the list, whose
  `AUTOEXEC.BAT` runs `W98RW /T` and `WINETEST /T`.
- **run** boots them in QEMU (Pentium III, 64 MiB, Sound Blaster 16, a
  640x480 desktop at 32 bits per pixel, set in the registry by
  `WINETEST.REG` before the runner starts, since Direct3D 8 and 9 make no
  windowed device on an 8-bit desktop, as on Windows 98) and
  passes when the log (`build/logs/winetest.log`) has `WINETEST: PASS`. The
  DirectX tests take about 15 seconds, the system DLLs' about 25 minutes
  (most of it tests that run to their time limit, on Windows 98 too).

CI runs `make winetest` on the 486 build after `make test`; the sources
and the tree are cached by the hash of `SHA256SUMS` and of the script.

## The system DLLs' tests

The tests of `kernel32`, `user32`, `gdi32` and `comctl32` lean on Wine's
own headers and test framework far more than the DirectX ones, so they are
built in Wine's tree, by Wine's build: `configure --enable-archs=i386`
with everything the tests do not need left out (`wine_without` in the
script), then `make` of `dlls/<dll>/tests/i386-windows/<dll>_test-stripped.exe`.
Wine's build is given `-include tests/wine/tree.h`: with `__WINESRC__`
defined, Wine's `winbase.h` reads the thread's last error, the process
heap and the process and thread ids straight from the NT thread and
process blocks, which Windows 98 does not have; `tree.h` includes those
declarations first without it, so the calls go to KERNEL32.

Each program is then linked again with Wine's own command line and two
more objects:

- `tests/wine/late.c`: the program's start (Wine's reads the NT process
  block), and the lookup of the functions in `tests/wine/late.lst`.
- the code `tools/winelate.py asm` makes from `tests/wine/late.lst`: the
  functions the tests import that Windows 98 lacks. Each gets its own
  import slot and a jump, so the program loads on Windows 98 and on
  win98rw; the first call looks the function up, and if it is not there it
  fails as a Windows 98 stub does (`ERROR_CALL_NOT_IMPLEMENTED`, 0) after
  taking its arguments off the stack. `scripts/winetest.sh late
  WIN98-EXPORTS.tsv` makes the list again from the export list of Windows
  98's DLLs (`tools/apigap.py exports`, made locally from the reference
  image and never kept in the repository).

The programs' headers say Windows 4.0, as Windows 98 wants. They are
`KERNEL32_T.EXE`, `USER32_T.EXE`, `GDI32_T.EXE` and `COMCTL32_T.EXE`
(`COMCTL~1.EXE` in 8.3 names).

## The runner and the records

`WINETEST.EXE` (`tests/wine/winetest.c`) reads `WINETEST.LST`, a copy of
`tests/wine/winetest.lst`. Each line names a program, one of its tests,
the record and a time limit:

```
DSOUND_T.EXE ds3d8 0 300
DDRAW_T.EXE ddraw7 crash 300
D3D8_T.EXE device 0 300
```

The record is the most failures the test may have, or how it ends today
when it gives no count: `crash` (it ends without the summary line Wine's
tests print, by an exception or by calling a function we do not have),
`timeout` (still running at the limit; the runner ends it), `nostart`
(a DLL it needs is not there) or `hang`: the test stops the whole system,
so the runner does not start it at all (a known bug to fix, never a
record to keep). From worst to best: hang, nostart, timeout, crash, then any count of failures, fewer being better. A test passes when
it does no worse than its record; the log says `same`, `better` or
`WORSE` for each. When a change makes a test better, lower its record in
the same change, so it cannot slip back unnoticed.

Each test runs as a child process with its output in a file, which the
runner copies to port E9h (QEMU's debug console), the first 200 lines of
each test (`/A`: all of them; `/L`: as the test writes them, for a test
that stops the system). Of a long output (over 256 KiB) without `/A` the
runner reads the first 200 lines and the last 16 KiB, where the summary
is. Only the test's own summary counts: a test that starts copies of
itself (user32 `msg`, `dde`) gets one summary line from each, and the
line starts with the process id, so the runner takes the one of the
process it started; a test whose own process dies is a `crash` even
when its children finished. When a test has ended, by itself or at its
time limit, the runner ends every process it started that is still
running, and theirs (found through Toolhelp32's parent process ids;
`WINETEST: ending process ...` in the log): a client or server left
behind by a test that timed out kept its windows and conversations, and
the tests after it waited for it until their own limits (`kernel32
virtual` or `user32 dde`, then `user32 input` timing out, and `comctl32
combo`, `updown`, `monthcal` and `listview` running fewer tests, in some
full runs and not others). The summary line per test is
`WINETEST: dsound:ds3d8: 757 tests, 26 failures, 0 skipped, 100 ms (list:
26): same`. When a test does worse than its record, the runner reads
its whole output once more and counts the failures by source line and
message, with the numbers in the message (handles, addresses, error
codes) written as `#`: `WINETEST: failures of user32:class x13 at
class.c:360: Wrong info instance #/# for class __test__`. The first 200
lines cannot show a new failure among thousands of recorded ones, and
these lines reach the CI log, where a run on the previous revision gives
the counts to compare (H05). A test that crashes or runs out of time where its record
has a count gets the last 40 lines of its output in the same way
(`WINETEST: output of ...`). The runner also writes `WINETEST.TXT` and, on port E9h,
`WINETEST-LST:` lines: the results in the list's format.

## On Windows 98

`scripts/winetest-ref.sh DISK.IMG` runs the same programs on Windows 98 in
QEMU and writes its results as a list (`build/wine/win98.lst`), so the
records can be read against what Windows 98 itself gives. DISK.IMG is a
raw disk image with Windows 98 installed that boots to the desktop, such as
the reference image of [../BENCH.md](../BENCH.md#the-reference-image) after its first
boot; its desktop needs 16 bits a pixel. The script works on a copy, puts the tests in `C:\WINETEST`, starts
the runner from a batch file in the Start Menu's StartUp folder and stops
QEMU at the runner's last line. After a test that times out Windows 98
starts no more programs, so the script then boots a fresh copy and goes
on with the tests left (also when a test stops the system: no progress
for the test's limit and two minutes more). `WINETEST_LIST=` runs another
list than `tests/wine/winetest.lst`. Win32 programs reach port E9h on Windows 98, so the log comes out the
same way. This runs locally only: the Windows image is never part of the
repository or of CI.

Wine's tests are written for Windows XP and later. On Windows 98 a
number of them fail too (Unicode window functions are stubs there, for
one), so a failure on win98rw is a lead, not a verdict: what counts is
what Windows 98 with DirectX 8.1 does, and where the two differ the
record follows win98rw's own documented choices.

The last such run is kept in `tests/wine/win98.lst` (copy
`build/wine/win98.lst` there when it is run again); it holds only results.

## Parts left out

A test that crashes or hangs checks nothing after that point, and a
test that floods its output with one failure per character or per event
runs into its time limit. Where Windows 98 fails in the same place, the
part is not something win98rw has to do, and it only hides the rest of
the test. `tests/wine/skip.lst` names such parts: a module, a test, a
function its `START_TEST` calls and why. `tools/wineskip.py` turns each
call into `if (0) f(...); else skip(...)` before the build (in Wine's
tree from the committed text, so taking an entry out restores the
call), so the rest of the test runs and the log says what was left out.

An entry needs Windows 98 to fail in the same function. To find it, run
the test on both systems with every line of output and every passing
check printed, so the last line names the check the crash or hang comes
after:

```
WINETEST_ARGS=/A WINETEST_REPORT_SUCCESS=1 WINETEST_LIST=some.lst \
    scripts/winetest-ref.sh WIN98.IMG
```

and, for win98rw, the same list on `build/wine.img` with `WINETEST /T /A`
and `SET WINETEST_REPORT_SUCCESS=1` in its `AUTOEXEC.BAT`. A part that
works on Windows 98 and not on win98rw stays in and keeps its record: it
is a bug to fix, not an entry. Taking a part out can let a test reach a
later bug of ours, so a new entry comes with a full run and new records.

A part that tests a call of a later Windows (2000, XP, Vista, 7), which
Windows 98 does not export, fails there as well: the test programs reach
such calls through `tests/wine/late.lst`, whose stubs fail as a missing
function does. Such a part is an entry too when nearly all its failures
come from that call (console fonts and titles, timer queues,
`VerifyVersionInfo`, mount points, activation contexts, raw input, the
font calls of Windows 2000, `CoGetApartmentType`). A part that only
touches such a call among others stays in.

**New exports move the records.** A test that finds a function runs the
part it skipped before. When #615 added exports that Windows 98 has,
`locale`, `time` and `brush` reached checks that fail on SE too, and
their records went up by those. `sync` got a real `SignalObjectAndWait`
to call, which fails 10000 times on SE as well, so that part is left out.
`volume` met `FindFirstFile` on a drive that is not there, B:, and
[stopped the system](../testing/win32.md#less-common-exports): that was
our bug. Run the full list on the branch when exports are added.

**A record is a count of the full list on CI's build.** Two things move
a count between runs of the same code:

- What the tests before it leave. `d3d8 device` crashes with the desktop
  at 1024x768, so `monitor` found two modes more that it can test (80, 78
  alone; 86 both ways since 27 December 2026). `sysparams` puts back the sizes of the window frame from the
  registry, so `WINETEST.REG` has them, as Windows 98 does; without them
  the later tests ran with narrow caption buttons. A test that is worse
  only in the full list usually shows a bug of ours all the same: icons of
  ended programs filled a table of 256.
- The compiler. `virtual` (a handle) and `font` (widths, after
  `GetCharABCWidthsI`, which Windows 98 lacks)
  read their own variables that a failed call never set. The records are
  those of the toolchain container.

A few tests give up before their first check because their set-up uses a
call that Windows 98 fails: `RegisterClassW`, or a function that is
looked up and called without a check. `tests/wine/edit.lst` changes
such a line of the test (module, test, the old text ` => ` the new one).
Each old text must be in the file exactly once, so a new version of the
tests stops the build instead of losing the change. It is for set-up
only, never for a check. `comctl32 tab` is changed for the same reason
although it goes on: `GetTextMetricsW` fails, and the test compared
every width with what was on the stack.

### Windows 98 SE expectations

For the system tests, [winese.py](../../tools/winese.py) runs after the
setup edits on the pinned Wine 11.0 sources. It changes the following
checks in the generated tree. A missing edit location stops the build.
The historical SE measurements below used the earlier tests.

- `user32:msg` checks the [SE sequences](../testing/win32.md#the-order-of-messages-and-events)
  for Ctrl+N, context requests, atom titles, radio keys, minimized windows, first painting
  and changes of child position during scrolling. It uses ANSI style and paint calls and
  checks that DrawMenuBar preserves the last error on a destroyed window. The cross-process
  copy checks a 1 MiB buffer on both sides, within the 64 MiB guest's memory budget.
- `user32:msg` checks a peeked timer after cancellation, both forms of queued quit after window
  destruction, all eight asynchronous WM_NOTIFY returns, class creation and replacement of a
  window procedure on a registered ANSI class. The region test checks one location event on clear.
- `user32:msg` checks [combo focus and list selection](../testing/win32.md#list-boxes-and-combo-boxes)
  on SE, including two out-of-range indices and a cleared selection. The [paint checks](../testing/win32.md#what-is-painted-when)
  expect empty regions for inverted rectangles and check both SE desktop redraw paths.
  The rectangle, region and four frame checks must agree within a run.
- `user32:msg` checks both outcomes of a cross-thread self-parent request. It uses queued timer
  messages for all ten callback exceptions and checks the 55 ms SE tick as well as faster clocks.
  Popup tests require WM_QUERYNEWPALETTE even when SE omits the foreground event. The two
  observed SW_SHOWNOACTIVATE orders depend on the SWP_NOACTIVATE flag.
- `user32:msg` removes global hooks that SE accepts without a module. It checks all hook
  IDs for both thread and global installations, the last error and successful removal.
  The injected mouse inputs still run in both threads with no low-level callback on SE.
  The hook cleanup test gets its module with GetModuleHandleA. The recursive tests use
  ANSI APIs, verify the keyboard target before injecting input and release F3 afterwards.
  The global event and mouse hook tests run last among input tests. When they ran first,
  SE reported no queued keys in both PeekMessage and the accelerator test. The former
  can now reach its PM_QS check and the latter exercises its key sequences. In some
  boots the queue tests still report that key or mouse events did not arrive.
  The menu test releases Alt before the first shortcut. An Alt+Tab retry resets the input
  flags before pressing Alt again. The get-message and mouse callbacks stop peeking at
  depths 18 and 12 because unbounded peeks hang SE. Both must reach those depths.
- In `user32:scroll` the [SE scrollbar procedures](../testing/win32.md)
  receive the original structure checks. Windows 98 has no SBM_GETSCROLLBARINFO.
  Setting a range adds the requested bar even when the opposite bar exists.
  Both ranges remain uninitialized during WM_CREATE. The 243 checks have a
  zero-failure limit.
- Seven scrollbar diagnostics in `user32:msg` check the actual WM_USER offsets for each
  visible top-level and child window. An unchanged client size must not add a reorder event.
- The menu sequences check reuse of the first popup, the nested window lifetime,
  WM_MENUCOMMAND packing and early termination during WM_ENTERMENULOOP.
- The 15 WM_DEVICECHANGE posts must fail without changing last error or waking the queue.
  The interthread probe uses WM_APP+10 because SE uses WM_USER+10 for scrollbar queries.
- The dialog tests use ANSI subclassing and set WS_CHILD through SetWindowLongA.
  The Unicode callback tests require ERROR_CALL_NOT_IMPLEMENTED and no delivery.
- The EDIT IME checks in `user32:msg` expect zero status and failed composition calls on
  US English SE. They verify the absence of generated characters and the unchanged text.
  Closing a popup with capture must report EVENT_SYSTEM_CAPTUREEND before WM_CAPTURECHANGED.
- `user32:msg` uses ANSI events to run the interthread test on SE. It dispatches a window timer
  with no callback because passing a procedure address here hangs SE. Both the sending and
  receiving threads check that activation context exports are absent. The receiver checks
  its thread ID and delivery mode for both SendMessage and PostMessage.
- `user32:msg` checks the single desktop before running all four desktop painting tests.
  It requires error 120 from CreateDesktopA, OpenInputDesktop, GetUserObjectInformationA and
  SwitchDesktop, checks the thread desktop and runs the callbacks in their original threads.
  It keeps all WS_EX_COMPOSITED inputs and expects the ordinary redraw regions on SE.
- `user32:msg` keeps the [list box](../testing/win32.md#list-boxes-and-combo-boxes) visible during
  painting. It checks all 100 creation events, the four scrollbar value changes and the final count.
  It reads the strings back with LB_GETTEXT because WM_MEASUREITEM on SE supplies opaque data for
  LBS_HASSTRINGS. The sorted owner-data case still checks the application's pointers.
- `user32:msg` creates and subclasses the foreground helper with ANSI calls and runs its ANSI message loop.
  The button style test checks that GetWindowLongW fails with error 120, then reads all 16 initial styles and
  256 transitions with GetWindowLongA. The image test uses GetObjectA for the five bitmap sizes since
  GetObjectW fails on SE. Both button tests passed in isolation on SE and win98rw with no skips.
- `user32:msg` expects the [hot key messages observed on SE](../testing/win32.md#hot-keys).
  It checks that a global WH_KEYBOARD_LL hook fails without changing the
  last error, so there are no low-level callbacks in the sequences. It
  injects Alt with VK_MENU and checks QS_POSTMESSAGE with QS_HOTKEY clear.
  `user32:input` checks error 120 for the wide hook calls and only unhooks
  a returned handle. Both tests still run the key sequences.
- `user32:dce` saves the resolution and colour count of the screen DC and
  expects the same values after release. The window cache DC is a separate
  case. In `monitor`, SE reports zero for DESKTOPHORZRES, DESKTOPVERTRES
  and VREFRESH. The ordinary HORZRES and VERTRES checks still use the mode.
- `gdi32:bitmap` and `dib` distinguish the [return colour](../cleanroom/paths.md)
  from the pixel on a monochrome DDB. For plain RGB the pixel is white
  from R + 2G + B = 508. SetPixel and GetNearestColor return that pixel with
  B in the high byte, except that B = 255 returns the request. The SE
  comparison covered all 58,320 RGB cases of the bitmap loop and 8,704
  plain RGB calls on the two DDB destinations in dib. Palette requests and
  DIB section pixels keep their existing checks.
- `gdi32:dib` checks that CreateDIBSection rejects six mask triples with
  both the handle and bits pointer null. There are three source and four
  destination cases. Each unavailable source consumes one reference image
  and one bounds entry so that the next supported drawing is compared with
  its own reference. [FORMATS](../testing/win32.md#icons-and-pictures)
  exercises the masks independently.
- `comctl32:pager` keeps the failures for missing controls and the message
  checks. When creation fails it reports the six dependent size checks as
  skips instead of comparing uninitialised rectangles. With a window,
  each measurement requires GetWindowRect to succeed. With
  [SysPager](../testing/win32.md#syspager) the six measurements run.
  On 29 December 2026 the initial window implementation gave 229
  failures. After the child notification conversions, two local runs
  of the 486 build on QEMU Pentium III gave 24 failures. Bringing the
  selected child to the top restored the missing WM_WINDOWPOSCHANGED
  when switching back to a visible child. Two more runs gave 23
  failures in `test_wm_notifyformat`. All 23 also failed on SE.
  Its other 319 failures came from the notification tests that sent
  WM_NOTIFY with SendMessageW.

  On 30 December 2026, the same local i486 test executable passed
  2960 checks with no skips on both Windows 98 SE and win98rw in
  QEMU (Pentium III, 64 MiB). Check RegisterClassW and CreateWindowW
  independently for a zero result and ERROR_CALL_NOT_IMPLEMENTED
  (120). Use the built-in STATIC class for the second call. Then
  register and create ANSI windows and run both NFR_ANSI and
  NFR_UNICODE cases. SendMessageA carries the original Unicode
  notification codes and wide buffers, as in PAGETEST. The historical
  `win98.lst` entry of 342 predates this change.

### USER32:msg on Windows 98 SE

Compare the same i486 executable on both guests. Use the final summary
from the parent process. Children can finish earlier and print their
own summaries. Check for a complete run, compare failures by test and
line, then review skips separately. Reproduce a difference on SE before
changing USER32. If SE gives the same answer, adjust the expectation in
[`winese.py`](../../tools/winese.py) and retain the check on both systems.

A local comparison on 30 December 2026 used the timer test from
[#968](https://github.com/Ultrarr/win98rw/pull/968), Wine 11.0 headers
and QEMU with `-cpu pentium3 -m 64 -vga cirrus`.

| Guest | Passed | Failed | Skipped |
|---|---:|---:|---:|
| Windows 98 SE | 31460 | 0 | 9 |
| win98rw | 30688 | 135 | 10 |

Both guests handled all ten queued timer exceptions. The remaining
failures vary between runs. Check focus and activation first, including
`test_SetFocus` and `test_ShowWindow`. Keep the
[per-thread input work](../plan/win32.md#h-stability-and-compatibility)
separate from individual message fixes.

[Full on `b8b10306`](https://github.com/Ultrarr/win98rw/actions/runs/52771872312)
stopped in the Wine test build before this comparison. The corrected
exception frame built locally with Wine 11.0 and MinGW headers. The
numbers above describe one local test only.

<a id="what-they-find-today"></a>

## Recorded results

These Wine 11.0 measurements describe the builds under test. For the
current pass criteria, use [`winetest.lst`](../../tests/wine/winetest.lst).
For the later DXT and YUV checks see [D3D8TEST](d3d8.md#dxt-and-packed-yuv-storage).

| DLL | Tests that run to the end | Tests that crash | Not started |
|---|---|---|---|
| ddraw | `d3d` (0), `ddrawmodes` (0), `dsurface` (15), `refcount` (0), `visual` (0) | `ddraw1`, `ddraw2`, `ddraw4`, `ddraw7` | |
| dsound | `capture` (0), `ds3d` (0), `ds3d8` (0), `dsound` (0), `dsound8` (0), `duplex` (0), `propset` (0); `test_implicit_mta` of `dsound` and `dsound8` is left out (it checks `CoGetApartmentType`, a Windows 7 call) | | |
| dsdmo | `dsdmo` (0) | | |
| d3d8 | `device` (0), `stateblock` (0), `visual` (0) | | |
| d3d9 | `d3d9ex` (skipped), `device` (0), `stateblock` (0), `visual` (0) | | |

### What is left of Direct3D 8 and 9

On 31 December 2026 the seven Direct3D entries ran together in QEMU
on i486 VBE with OPENGL32 and W98GL. All six supported programs finished
with zero failures. The numbers in parentheses are skips. The seventh,
`d3d9ex`, skips because there is no `Direct3DCreate9Ex`.

| Runtime | device | stateblock | visual |
|---|---|---|---|
| Direct3D 8 | 55749 (25) | 9194 (0) | 111 (60) |
| Direct3D 9 | 1042 (108) | 14463 (0) | 187 (133) |

The last 90 failures in Direct3D 8 concerned [fullscreen windows](d3d8.md#fullscreen-windows-on-se).
The SE comparison ran individual cases because the full Wine device test
crashes on the Rage Pro. The test adapter checks SE's message order, the
selected window and the mode and device state after a desktop change.
All seven limits are zero. Hardware vertex processing remains a source of skips.

The historical breakdown below starts with the earlier 713 failures
in Wine 11.0's Direct3D 8 device test.

| Lines of d3d8 `device.c` | Failures | What |
|---|---|---|
| 6563 | 322 | image surfaces and scratch textures in DXT, YUY2 and UYVY were refused. [Storage and lock checks](d3d8.md#dxt-and-packed-yuv-storage) now pass on the SE reference device and win98rw. This count predates that change. |
| 9091, 9130 | 183 | texture levels were scattered. [D3D8TEST](d3d8.md#direct3d-8-texture-locks-and-mip-levels) now checks consecutive system and scratch levels against SE. This count predates the fix. |
| 2785 to 2824, 3131 to 4785 | 95 | window messages, styles and focus around a full-screen device, a device window that is not the focus window |
| 10039, 10042 | 62 | default-pool 2D textures allowed locks without dynamic usage. D3D8TEST now checks rejection on both interfaces and dynamic writes against SE. This count predates the fix. |
| 1490 | 19 | 24-bit modes in the list; SE lists them too |
| 6902 to 6957 | 16 | textures whose sides are no power of two |
| the rest | 16 | D32 as a depth buffer, creating P8 textures, palettes with alpha, `UpdateTexture` on a locked texture |

A separate seven-test QEMU run on 30 December 2026 compared the same
486 build and VBE profile before and after the texture, adapter and
validator fixes. `device` went from 418 to 396 failures for Direct3D 8
and from 49 to 20 for Direct3D 9. The 27 [shader validator](d3d8.md#adapter-queries-and-shader-validation-on-se)
failures disappeared. Both `stateblock` counts stayed at zero and both
`visual` counts at five. `d3d9ex` was skipped. These are local results
for that order, separate from the full Wine sequence and its limits.

On 31 December the same seven tests, with OPENGL32 and W98GL on the
disk, reached 114 and 17 failures in `device` after the resource fixes.
[The Direct3D test adapter](../../tools/wine_se.py) verifies the Wine
hash and changes the build copy only. No additional test is skipped.

- On SE with DirectX 8.1 REF, a second managed unlock gives INVALIDCALL
  on a surface and DRIVERINTERNALERROR through its texture. A locked
  source level prevents UpdateTexture on both REF and the Rage Pro HAL.
- REF has separate power-of-two restrictions for cube and volume textures.
  In managed 256×256 A8 and A8R8G8B8 textures every pair of successive
  levels had an allocation gap, also on each of the six cube faces.
  The test now writes distinct bytes and checks them after relocking.
  In system and scratch memory it still checks exact offsets.
- D32 matched both render targets on the SE software device. Both tests
  compare the match result to the software device's D32 format support.
- The Rage Pro HAL rejects P8 outside scratch and accepts only opaque
  palette entries. The REF device advertises P8 and alpha palettes and
  accepts both. Our device lacks these capabilities, as does the HAL.

On the same local profile the [windowed flip fix](d3d8.md#windowed-back-buffers)
brought both `visual` programs to zero failures with the original Wine
checks (111 and 187 checks respectively). Both limits are now zero.
The earlier 16-bit SE run below could not distinguish a missing rotation
from an alpha-byte mismatch. The 32-bit probes read each buffer separately.

After the mode and format corrections the same seven-program run had
93 failures for Direct3D 8 and three for Direct3D 9, all in the window
and focus tests. The mode list is shorter because it omits RGB24.

With a helper thread owning the foreground window, both SE runtimes
returned NULL to the test thread's GetFocus. The USER32 change alone left
90 D3D8 device failures and zero D3D9 failures in the local run. Direct3D 9
still skips 108 device cases, including hardware vertex processing.
The SE input test also sees the focused window across a direct
AttachThreadInput link. DXTEST checks the foreground and focus before,
during and after the link. This leaves the general queue work under H20.

DirectInput's tests are not built: most of them need a HID driver stack
(Wine's test drivers, `hid.dll`, `setupapi`) that Windows 98 does not
have.

What Windows 98 with DirectX 8.1 (the reference image) gives for the same
programs (`tests/wine/win98.lst`):

| DLL | Tests that run to the end | Tests that crash | Not started |
|---|---|---|---|
| ddraw | `d3d` (0), `ddrawmodes` (0), `dsurface` (5), `refcount` (0), `visual` (0) | `ddraw1`, `ddraw2`, `ddraw4`, `ddraw7` (they end with exit code -1 and no summary) | |
| dsound | `capture`, `ds3d`, `ds3d8`, `propset` (0), `dsound` (4), `dsound8` (6) | `duplex` | |
| d3d8 | `device` (12), `stateblock` (0), `visual` (0) | | |
| d3d9 | | | all: DirectX 8.1 has no `D3D9.DLL` |

The `d3d8` counts are from a card without Direct3D, where most of these tests are skipped. With the Rage Pro
and its own driver in 86Box (27 December 2026, tests changed to ask for a 16-bit back buffer) SE has `stateblock` 0, `visual` 5 at the same
five lines as win98rw, and `device` crashes after line 2183, by then with 12 failures. So for most of `device` there is no count of SE.

The `ddraw` counts of SE are from a 16-bit desktop. On one of 8 bits its RGB device
does not start and `d3d` ends at once with one failure, which was the count here before
27 December 2026.

The 15 failures of `dsurface` are the memory of surfaces that name none. The test wants video memory; our VBE
driver has no blitter, so [they go to system memory](ddraw.md#surfaces-and-memory), where copies are faster. SE skips
that part: CIRRUSMM.DRV reports nothing in video memory. With the same CIRRUSMM.DRV on
win98rw `d3d` and `ddrawmodes` have 0 failures and `dsurface` 1, at a line that fails on SE too. SE's other four are
`GetDDInterface` with a null pointer, which it accepts, and three reference counts of DirectDraw objects.

### The system DLLs

The same for the system DLLs' tests (Wine 11.0, 2026-12-23): the record
on win98rw, then what Windows 98 gives. A count is the number of
failures; Windows 98 fails many of Wine's tests too, since they are
written against later Windows versions.

The [current CI limits](../../tests/wine/winetest.lst) can change after a
measurement. For `user32:input` the table records 526 failures on
23 December. The limit became 638 in #768 on 24 December. The runner
accepts a count up to and including the limit. With the SE checks above,
the limits for bitmap, dib and pager are 312810, 2752 and 0 respectively.
The dce and monitor limits remain 1 and 86. The `msg` entry allows 295
failures in 360 seconds. See the [paired SE run](#user32msg-on-windows-98-se)
for the parent counts after the test changes.

| DLL | Test: win98rw / Windows 98 |
|---|---|
| kernel32 | `actctx` 0 / 0, `atom` 98306 / timeout, `change` 148 / 148, `codepage` 109 / 500, `comm` 0 / 0, `console` 98 / timeout, `debugger` 3 / crash, `directory` 7 / crash, `drive` 4 / 56, `environ` 240 / 244, `fiber` 0 / 0, `file` 37458 / crash, `format_msg` 12 / 402, `generated` 0 / 0, `heap` 3636 / crash, `loader` 9 / crash, `locale` 570 / timeout, `mailslot` 41 / 56, `module` 17 / crash, `path` 99477 / timeout, `pipe` 0 / 0, `power` 0 / 0, `process` 419 / 450, `profile` 183 / 181, `resource` 0 / 0, `sync` 26 / crash, `thread` 20 / crash, `time` 41 / 42, `timer` 4 / 5, `toolhelp` 0 / 0, `version` 2 / 66, `virtual` 2316 / 1 (the SE entry is from [win98.lst](../../tests/wine/win98.lst), three come from a handle the test never set), `volume` 96 / 124 |
| user32 | `broadcast` 10 / 10, `class` 128 / crash, `clipboard` 144 / 157, `combo` 35 / 57, `cursoricon` 900 at most / 906 (it varies with the pointer), `dce` 1 / 11, `dde` 28 / 129 (measured again on 2026-12-27: the 0 written here before was a child's; 531 of our 776 tests run there), `dialog` 78 / 27 (Windows 98 ends in it before the rest: `CreateWindowExW` is a stub there; most of ours are in the functions after that), `edit` 27 / 38 (Windows 98 without the two functions that hang or crash there), `generated` 0 / 0, `input` 526 / timeout (3 of them: `SetForegroundWindow(NULL)`, after a `CreateWindowW` that fails, gives FALSE), `listbox` 82 / 120, `menu` 410 / timeout (its functions one by one: 462), `monitor` 86 / 110, `msg` 1044 / unreliable (the old runner could count a child, see the [parent comparison](#user32msg-on-windows-98-se)), `resource` 2 / 3, `scroll` 0 / 12 (original SE expectations before adapting the test), `static` 30 / 45, `sysparams` 50 / 78, `text` 603 / 542, `uitools` 0 / 0, `win` 2029 / crash, `winstation` 0 / 0, `wsprintf` 0 / 0 |
| gdi32 | `bitmap` 312810 / crash, `brush` 34 / 100, `clipping` 6 / 6, `dc` 43 / 63, `dib` 2752 / timeout, `font` 285 / crash, `gdiobj` 3 / 4, `generated` 0 / 0, `icm` 7 / 8, `mapping` 9 / 9 (the mapping modes have Windows 98's extents since #701), `metafile` 784 / timeout ([its functions one by one](../testing/win32.md#wine-comparisons-by-function)), `palette` 1521 / 1048, `path` 66 / 67, `pen` 400 / 704 |
| comctl32 | `animate` 0 / 1, `button` 3 / 3, `combo` 70 / 72 (three of them print a rectangle that was never set: `GetWindowRect(NULL)` fails, as there), `datetime` 4 / 4, `dpa` 4 / 3, `edit` 3 / 3, `header` 3 / 4, `imagelist` 37 / 208, `ipaddress` 21 / 23, `listbox` 3 / 3, `listview` 11 / 37, `misc` 84 / timeout, `monthcal` 7 / 3, `mru` 0 / 3, `pager` 378 / 342, `progress` 3 / 3, `propsheet` 5 / 9, `rebar` 16 / 441, `static` 3 / 3, `status` 13 / 23, `subclass` 0 / 62, `syslink` 3 / 3, `tab` 60 / 0, `taskdialog` 3 / 3, `toolbar` 30 / 31, `tooltips` 21 / 30, `trackbar` 4 / 3 (the fourth is the test disk, which has no taskbar: a window that becomes active moves in front of the windows below a topmost one, and its owner hears of that only where there is one), `treeview` 10 / 11, `updown` 3 / 3 |

Where win98rw does worse than Windows 98, by theme (the next fixes):

- USER32: the input state of a thread (`win`), which the [plan](../plan/win32.md#h-stability-and-compatibility) has as H20.
  [Painting](../testing/win32.md#what-is-painted-when) and DCs (`dce`) follow SE since then, and so do
  [MDI windows](../testing/win32.md#mdi-windows). Dialogs and menus follow SE since H15
  ([rules](../testing/win32.md#dialogs-and-menus)), the EDIT control since H12
  ([rules](../testing/win32.md#messages-of-an-edit-control)),
  [list boxes and combo boxes](../testing/win32.md#list-boxes-and-combo-boxes),
  [the states of a window](../testing/win32.md#the-states-of-a-window) and
  [the system parameters](../testing/win32.md#system-parameters) since H16. One failure of `static` and one of `process`
  come from following SE: a bitmap control without a bitmap has no size and paints nothing, and
  `GetProcessVersion` fails for the process of `winver.exe`, which is not there to start. Until H01 (2026-12-23) twelve of the system DLLs' tests
  crashed or ran out of time; [what they found](../testing/win32.md#wine-system-dll-entries).
  Two records of USER32 went up with [its last exports](../testing/win32.md#less-common-exports-of-user32)
  (2026-12-23), as more of the tests runs: `SetProcessDefaultLayout` is there now, so `win` tries mirrored
  windows, which Windows 98 SE does not mirror either (+6), and `SetWinEventHook` works, so `msg` checks
  the events among the messages in the order of NT (+193).
- GDI32: `font` went from 618 to 263 failures with
  [raster fonts enlarged as on Windows 98](../cleanroom/raster-fonts.md) (2026-12-23). Most of what is left fails there too:
  the `W` and glyph index functions it only has as stubs. Not there: the name of our MS Sans Serif in the lists of fonts. `brush`, `clipping`, `path` and `gdiobj` are level with it
  ([rules](../cleanroom/paths.md)). In `palette`, all but two failures come from
  `test_system_palette_entries`, which expects NT's answer for a device
  without a palette (no entries copied, black in 10–245). Windows 98
  fails it too: it copies halftone colours there
  ([measured](../cleanroom/ati-base.md#system-and-halftone-palettes)),
  and its own count comes almost all from that function. The test reads
  three DCs: the screen (halftone colours), a metafile DC (on win98rw a
  memory DC with a 1-bit bitmap, so the constant grey) and a bad handle
  (nothing copied), and every untouched entry fails as well. The other
  two are `DIBINDEX` colours. The record of `bitmap` went up by 1,676
  with [SE's rows of a DIB](../cleanroom/dib-rows.md#wines-test): the
  test expects NT's. It went up by 13 more when `GetDIBits` began to
  answer a question for the format [as SE does](../cleanroom/dib-rows.md#asking-for-the-format).
- COMCTL32: `listview` and `monthcal`
  ([mostly manifests and `WM_NCPAINT`](../testing/win32.md#list-view)), `header` (custom height), `updown` and `trackbar` (message
  sequences at creation that USER32 sends differently). The `tab` count
  depends on stack garbage: the test reads `GetTextMetricsW`, which
  fails on Windows 98 too, so both counts vary from run to run. USER32's
  local window classes belong to the module that registered them since
  H05, and an application global class to its process, and since
  2026-12-24 every module finds the classes that it finds on SE
  ([measured](../testing/win32.md#window-classes-of-several-modules)),
  which took `class` from 296 to 129. What is left are the test's NT
  details: changing `GCLP_HMODULE` does not move a class to another
  module, for one. `monitor` went from 70 to 80, since
  `EnumDisplayDevices` now describes SE's `Default Monitor`, and the test
  wants NT's names; SE has 110. It went on to 86 with
  [SE's mode changes](../testing/display.md#changing-the-mode): a
  `DEVMODE` with a size of 0 fails (2 checks), and 13 modes of the test's
  list can be tested instead of 9, each with one failure of `ClipCursor`.
  SE fails the same checks as often.
  `win` went from 2007 to 2029: a window made with a null instance belongs
  to the program on SE (`GWL_HINSTANCE`), where NT leaves 0. One check
  wants the 0. `test_topmost` uses it to pass over its own helper windows
  when it walks the Z order, so 21 checks now stop at the grandchild or
  the owner. The order itself did not change.
  In #684 `msg` went from 1052 to 1055. The old test expected NT's
  refusal of a global hook without a module and left the hook installed
  on SE (`APIPROBE /G:classes`, `API hook` lines). The
  [SE test](#windows-98-se-expectations) now removes these hooks.
- Following SE made four counts higher on 2026-12-23, since the tests want
  NT's answers: `file` (NT opens files together that SE refuses with 32, and
  an open that succeeds leaves the last error alone on SE, where NT sets 0),
  `module` (`FreeLibrary` of a bad handle gives 6), `cursoricon`
  (`LoadImage` leaves the last error alone too) and `metafile`
  ([who holds a metafile's file](../testing/win32.md#less-common-exports)).
- KERNEL32: `process` (H11). `thread` runs to its end since SSE is on; its
  first thread's x87 control word is 37Fh, as on Windows 98, where the
  test wants 27Fh. The `debugger` test can check
  little of the debugging API on a Windows 98 system: its loops need
  `CheckRemoteDebuggerPresent` (Windows XP) and skip, and its
  just-in-time part sets the NT registry key (Windows 98 reads WIN.INI);
  `DBGTEST` checks the API ([cleanroom/debug-api.md](../cleanroom/debug-api.md)).
  What is left are three `UnhandledExceptionFilter` checks of Windows NT's
  `EXCEPTION_NESTED_CALL`.
