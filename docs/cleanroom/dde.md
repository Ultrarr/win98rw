# DDE: the messages, DDEML and the shell's Program Manager server

Dynamic Data Exchange is how Windows programs of the 1990s talk to each
other: a client asks a server for data, sends it data or commands, or
asks to be told when an item changes. Setup programs use it to make their
program group ("Program Manager, create a group and add these items"),
and the shell of Windows 95/98 still answers that. Code:
`w32/user32/dde.c` (packed lParams, memory between processes),
`w32/user32/ddeml.c` (DDEML), `w32/shell32/progman.c` (the shell's
server), `shell/shell.c` (starts it), `w16/dde16.c` (16-bit programs). Tests: GUITEST 176-179 (a DDEML
server and a second process as its client, with DDEML and with the
messages by hand), SHELL /T 40-45 (the Program Manager server, 45 from a
16-bit program), W16TEST 107-113 (16-bit programs), Wine's `user32:dde`.

Sources, all public: the Windows SDK's (for 16-bit programs the Windows
3.1 SDK's) descriptions of the DDE messages
(`WM_DDE_INITIATE` to `WM_DDE_EXECUTE`, the `DDEACK`, `DDEADVISE`,
`DDEDATA` and `DDEPOKE` structures, `PackDDElParam` and its relatives),
of the DDE Management Library (the `Dde*` functions, transaction types,
error codes, `CONVINFO`), and of the shell's DDE interface (the Program
Manager commands and the group requests); the behaviour Wine's
conformance tests `user32:dde` and `shell32:progman_dde` record from
Windows. Points marked "our choice" are not specified there.

## The messages

| Message | wParam | lParam | Sent or posted |
|---|---|---|---|
| `WM_DDE_INITIATE` 3E0h | client window | low word: atom of the service (0: any), high word: atom of the topic (0: any) | sent, usually to every top-level window |
| `WM_DDE_ACK` 3E4h, answering INITIATE | server window | low: atom of the service, high: atom of the topic | sent by each server that takes the conversation |
| `WM_DDE_TERMINATE` 3E1h | sender | 0 | posted; the other side posts one back |
| `WM_DDE_REQUEST` 3E6h | client | low: clipboard format, high: atom of the item | posted |
| `WM_DDE_DATA` 3E5h | server | packed: handle of a `DDEDATA` block (0: the item changed, no data), atom of the item | posted |
| `WM_DDE_POKE` 3E7h | client | packed: handle of a `DDEPOKE` block, atom of the item | posted |
| `WM_DDE_ADVISE` 3E2h | client | packed: handle of a `DDEADVISE` block, atom of the item | posted |
| `WM_DDE_UNADVISE` 3E3h | client | low: format (0: all), high: atom of the item (0: all) | posted |
| `WM_DDE_EXECUTE` 3E8h | client | handle of the commands, a string | posted |
| `WM_DDE_ACK`, answering the others | sender | packed: status word, atom of the item or the handle of the commands | posted |

The status word: bit 15 the message was taken (`fAck`), bit 14 the
receiver is busy, the low byte is the application's. The blocks start
with a word of flags (bit 15 `fAckReq`: answer with an ACK; bit 14
`fDeferUpd` in `DDEADVISE`: tell that the item changed without sending
it; bit 13 `fRelease`: the receiver frees the block; bit 12 `fResponse`
in `DDEDATA`: the answer to a REQUEST) and a word with the clipboard
format; the data follows.

Atoms in messages are global atoms. Whoever makes an atom for a message
gives it up; the receiver of the last message that carries it deletes
it: the client the atoms of the INITIATE it sent and those of the ACK it
got, the receiver of an ACK the item's atom.

### Packed lParams

`PackDDElParam(msg, lo, hi)`: for ACK, ADVISE, DATA and POKE a block of
global memory holding the two values, whose handle is the lParam; for
EXECUTE the handle itself (`hi`); for the others `MAKELONG(lo, hi)`.
`UnpackDDElParam` reverses it (lParam 0 of a packed message: both values
0 and FALSE), `FreeDDElParam` frees the block, `ReuseDDElParam` turns
the lParam of one message into that of its answer, keeping the block
when both are packed. A packed lParam that is no block of the calling
process is read as two words in place (our choice: programs brought over
from 16-bit Windows post `MAKELONG(status, atom)` without packing it).

### From one process to another

Global memory belongs to the process that allocated it. When a
`WM_DDE_*` message is posted to a window of another process, the queue
takes a copy of the values and of the memory the message names (the
data, poke or advise block; the commands); when the receiving thread
takes the message from its queue, it gets global memory of its own with
the same bytes and, where the message is packed, a packed lParam of its
own. The sender's pack is freed once the message is posted. Posted to a
window of the same process, a message goes as it is.

The commands of an EXECUTE come back in its ACK, and the client frees
them then: USER32 remembers the client's handle with the server's copy,
and the server's ACK reaches the client naming the client's own handle
(the copy is freed).

What this leaves to the programs (our choice; Windows frees more for
them): a block is freed by the process that holds it. DDEML does so for
its own blocks. A program that posts by hand a block with `fRelease` to
another process and expects the receiver's free to take its own block
too keeps that block until it ends.

Messages sent rather than posted (INITIATE and its ACK) carry only
atoms and window handles and cross as they are; a window's procedure
runs in the window's own thread.

## DDEML

DDEML is a layer over these messages, so a DDEML program and a program
that handles the messages itself understand each other.

- **Instances.** `DdeInitialize` makes an instance for the calling
  thread: a callback, filter flags (`CBF_*`, `APPCMD_CLIENTONLY`,
  `APPCMD_FILTERINITS`), and a hidden top-level window that hears
  `WM_DDE_INITIATE`. An instance id that is not the caller's gives
  `DMLERR_INVALIDPARAMETER`, kept as the last error of every instance of
  the thread. `DdeUninitialize` ends the instance's conversations and
  frees what it made.
- **String handles** are atoms of the process's local atom table (so
  `FindAtom` finds a handle's string and `GlobalFindAtom` does not);
  comparison ignores case; handle 0 is the empty string, whose length
  `DdeQueryString` gives as 1 (as Windows does). `DdeKeepStringHandle`
  counts the atom once more. Handles in a callback live until it returns.
- **Data handles** are objects of DDEML holding a copy of the bytes
  (`DdeCreateDataHandle`, `DdeAddData`, `DdeGetData`, `DdeAccessData`).
  A handle given to DDEML (a callback's answer, the data of a
  transaction) is freed by it unless it is `HDATA_APPOWNED`.
- **Servers.** `DdeNameService(DNS_REGISTER)` adds a service name; every
  instance that takes such news gets `XTYP_REGISTER` with the name and
  the name of this instance of it, `name(0xXXXXXXXX)` with the handle of
  its window in hexadecimal (and `XTYP_UNREGISTER` later). An INITIATE
  is answered when the service is one of the registered names, or, with
  the filter off (`DNS_FILTEROFF`), any: `XTYP_CONNECT` with topic and
  service for a named pair (its first long is the address of the
  client's `CONVCONTEXT` when the client is DDEML's, 0 for a client by
  hand, the second whether client and server are one instance), or
  `XTYP_WILDCONNECT`, whose answer is a data handle with `HSZPAIR`s
  ended by a zero pair. Each conversation the server takes gets a hidden
  window of its own and an ACK with new atoms, then
  `XTYP_CONNECT_CONFIRM`.
- **Clients.** `DdeConnect` sends INITIATE to every top-level window and
  keeps the first answer (the others get `WM_DDE_TERMINATE`);
  `DdeConnectList` keeps them all in a list (`DdeQueryNextServer`), and
  given an old list keeps its standing conversations and drops a second
  answer from the same server instance. No answer:
  `DMLERR_NO_CONV_ESTABLISHED`.
- **Transactions.** `DdeClientTransaction` posts REQUEST, POKE, EXECUTE,
  ADVISE or UNADVISE. Synchronous (a time-out in milliseconds): a
  message loop that dispatches every message of the thread runs until
  the answer comes, the time is over (`DMLERR_DATAACKTIMEOUT`,
  `POKEACKTIMEOUT`, `EXECACKTIMEOUT`, `ADVACKTIMEOUT`,
  `UNADVACKTIMEOUT`) or the server is gone (`DMLERR_SERVER_DIED`); a
  second synchronous transaction on the conversation meanwhile is
  `DMLERR_REENTRANCY`. `TIMEOUT_ASYNC`: the call returns an id and the
  callback gets `XTYP_XACT_COMPLETE` later (`DdeAbandonTransaction`
  drops it). Results as Windows gives them: a REQUEST returns the data
  handle and sets the result to 0; POKE, EXECUTE and the advise
  transactions return TRUE and set it to the server's status word; a
  refusal is `DMLERR_NOTPROCESSED`, a busy server `DMLERR_BUSY`; an
  EXECUTE without data is `DMLERR_MEMORY_ERROR`; a size of -1 with no
  data handle, or no item where one is needed, is
  `DMLERR_INVALIDPARAMETER`.
- **The server's side of them.** `XTYP_REQUEST` (answer: a data handle,
  sent with `fRelease`; nothing: a negative ACK), `XTYP_POKE` and
  `XTYP_EXECUTE` (answer: `DDE_FACK`, `DDE_FBUSY` or
  `DDE_FNOTPROCESSED`, which goes into the ACK), `XTYP_ADVSTART`
  (TRUE starts the loop), `XTYP_ADVSTOP`. `DdePostAdvise(topic, item)`
  asks the callback for each matching loop's data with `XTYP_ADVREQ` (the
  low word of the first long counts the loops still to come) and posts
  it, or posts the notice without data for a loop begun with
  `XTYPF_NODATA`. The client's callback gets `XTYP_ADVDATA`. A message
  the callback answers with `CBR_BLOCK`, and the messages of a
  conversation disabled by `DdeEnableCallback`, wait until callbacks
  are enabled again.
- **The end.** `DdeDisconnect` posts TERMINATE and waits up to 2 s for
  the partner's (our choice of time). When the partner ends it, the
  callback gets `XTYP_DISCONNECT`; a server's conversation is gone then,
  a client's handle stays until `DdeDisconnect` (`DdeQueryConvInfo`
  fails on it; `DdeReconnect` begins it again with its advise loops).
  When a program ends without saying so, or the partner's window is
  destroyed, the conversation's other side gets TERMINATE from USER32.
- `DdeQueryConvInfo` fills `CONVINFO` (status `ST_CONNECTED`,
  `ST_CLIENT`, `ST_ADVISE`, `ST_ISLOCAL` when both sides are DDEML's,
  `ST_ISSELF`, `ST_TERMINATED`, `ST_INLIST`, `ST_BLOCKED`; the state of
  the transaction asked about), `DdeSetUserHandle` keeps a value with a
  conversation or a transaction. `DdeImpersonateClient`,
  `ImpersonateDdeClientWindow` and `DdeSetQualityOfService` succeed and
  do nothing: Windows 98 has no security to take over.

### Our choices in DDEML

- Data sent with `fAckReq` in answer to a REQUEST gets its ACK, as the
  protocol says. (Wine's test records that Windows NT posts none and
  leaves `DMLERR_MEMORY_ERROR`.)
- `DdeInitializeW`, `DdeCreateStringHandleW` and `DdeQueryStringW` work
  (on Windows 98 they need the Unicode layer): strings are kept as ANSI.
  The commands of an EXECUTE are converted between wide characters and
  ANSI when one side's instance is of `DdeInitializeW` and the other's
  is not; no guess is made about text that looks like the other kind
  (Windows NT guesses, and Wine's test expects it).
- Up to 512 conversations in the system and 16 answers to one INITIATE.

## The shell's DDE server

`ShellDDEInit(TRUE)` in SHELL32 (ordinal 188, as on Windows 95/98; the
shell calls it when it starts, `ShellDDEInit(FALSE)` when it ends)
registers the services `PROGMAN`, `Folders` and `Shell` and takes
conversations on the topics `PROGMAN` and `AppProperties`.

A group is a folder in the Start menu's Programs folder
(`CSIDL_PROGRAMS`), an item a shell link (`.lnk`) in it; SHELL.EXE shows
the folders as submenus of Programs. The active group is the one last
created or shown, also by an earlier conversation; before any, items go
into Programs itself (our choice). There are no group windows (our
choice: Windows opens the group's folder window on `CreateGroup` and
`ShowGroup`).

### Commands (`WM_DDE_EXECUTE`)

One string holds one or more commands, each in square brackets:
`[Name(argument,argument...)]` or `[Name]`. Names ignore case; spaces
around names, arguments and brackets are skipped. An argument is in
double quotes (two quotes inside are one) or runs to the next comma or
the closing parenthesis; unquoted, it may not hold a square bracket;
parentheses in pairs inside it belong to it (our choice). The commands
run in turn; the first that is malformed, unknown or fails ends the
string, and the answer is negative. An empty string is refused.

| Command | Does |
|---|---|
| `CreateGroup(name[,path])` | makes the group's folder if it is not there; it becomes the active group. The second argument (a group file, or the common-group flag of Windows NT) is ignored. No name: refused. |
| `ShowGroup(name,show)` | the group becomes the active group; refused when it does not exist or the show state is missing |
| `DeleteGroup(name)` | deletes the folder with everything in it; refused when it does not exist |
| `AddItem(command[,name[,icon file[,icon index[,x[,y[,directory[,hot key[,minimized]]]]]]]])` | makes the link `name.lnk` in the active group (replacing one of that name) |
| `DeleteItem(name)`, `ReplaceItem(name)` | delete the item's link (`.lnk`, `.pif`, `.url`) from the active group; refused when there is none. After `ReplaceItem` the next `AddItem` took the old item's place in Program Manager; a folder has no places. |
| `Reload(name)`, `ExitProgman(save)` | accepted; there are no group files to read again, and the shell stays |
| `ViewFolder(path,...)`, `ExploreFolder(path,...)` | open the folder in the file manager |

Names: a character a file name cannot hold (below 20h, `/ : * ? " < > |`
and the backslash) becomes `_` in a group's or a new item's name, as on
Windows; leading spaces and trailing spaces and dots go (our choice), and
a name with nothing left is refused. `DeleteItem` and `ReplaceItem` take
the name as it is, so one with such a character finds nothing.

`AddItem`'s command is a program and its arguments. A program's path
with spaces should be in quotes; without them each space in turn is
tried as the end of the path. A program named without a path is looked
for as programs are (the directories of `SearchPath`, `.exe` when it has
no extension) and the command is refused when it is not found; one named
with a path may be missing, and its path then ends at the first space
after a file name with an extension. The item's name, when not given, is
the program's file name without its extension; the directory, when not
given, the program's folder; a nonzero last argument makes the link
start its program minimized. The positions are ignored.

### Requests (`WM_DDE_REQUEST`, text)

- Item `Groups` (or `PROGMAN`): the names of the groups, each followed
  by CR LF.
- Item *group name*: a line for the group, `"name",folder,number of
  items,show state`, then a line for each item, `"name","command",
  directory,icon file,x,y,icon index,hot key,minimized`, each ended by
  CR LF. A group that does not exist is refused.

Each command string and each request is written to the kernel's log
(`shell32: DDE ...`), so a setup program's dealings with the shell can be
read afterwards.

## 16-bit programs

16-bit programs share USER32's windows (win16-thunks.md, section 7.3),
so a 16-bit window and a 32-bit one talk to each other with the same
messages. Two things differ and are converted where a message enters or
leaves 16-bit code (`w16/dde16.c`; when 16-bit code posts or sends, and
when a 16-bit window procedure is called).

**The lParam.** In Win16 it is always two words (Windows 3.1 SDK):

| Message | Low word | High word |
|---|---|---|
| `WM_DDE_INITIATE`, its `WM_DDE_ACK` (sent) | application atom | topic atom |
| `WM_DDE_ACK` (posted) | status | item atom, or the commands' handle after an EXECUTE |
| `WM_DDE_EXECUTE` | 0 | commands' handle |
| `WM_DDE_REQUEST`, `WM_DDE_UNADVISE` | format | item atom |
| `WM_DDE_DATA`, `WM_DDE_POKE`, `WM_DDE_ADVISE` | memory handle | item atom |
| `WM_DDE_TERMINATE` | 0 | 0 |

Atoms are the same numbers on both sides (one global atom table). The
packed messages (posted ACK, DATA, POKE, ADVISE) are packed with
`PackDDElParam` towards 32-bit code and unpacked, and the packing freed,
towards 16-bit code. An ACK that 16-bit code sends, not posts, is the
answer to INITIATE and passes unchanged.

**The memory.** A 16-bit global handle and a Win32 one are different
things, so each block is copied when it crosses and the other side gets
a handle of its own kind. The structures inside (`DDEDATA`, `DDEPOKE`,
`DDEADVISE`, command text) have the same layout. Who frees what follows
the protocol's rules, with the converter standing in as the receiver on
one side and the poster on the other:

- EXECUTE: the copy lives until the ACK. The ACK names the poster's own
  handle again (the copy's handle is replaced by the original's), the
  copy is freed, and the poster frees its block as the protocol says.
- DATA, POKE, ADVISE with an answer expected (`fAckReq` in DATA; always
  for POKE and ADVISE): the pair is remembered with its item atom and
  the two windows. A positive ACK frees the original if the poster gave
  it away (`fRelease`; always for ADVISE); the receiver freed or kept
  its copy. A negative ACK frees the copy; the poster keeps the
  original.
- DATA without `fAckReq`: the original is freed at once when `fRelease`
  is set, as the receiver would.

Our choices: the table of blocks in flight has 48 entries, and when it
is full the oldest is forgotten (its copy stays allocated). An ACK is
matched to the oldest block of the same item between the same two
windows. A 16-bit program that takes `WM_DDE_*` messages out of its
queue and reads their lParam itself, without `DispatchMessage`, sees
the 32-bit form.

### DDEML.DLL of Win16

Ordinals 2-24, 26, 27, 36 and 37 (Windows 3.1 SDK), each on the USER32
function of the same name. The instance, `HCONV`, `HSZ`, `HCONVLIST`
and `HDDEDATA` are 32 bits wide in Win16 too and pass as they are, so a
16-bit instance is an ANSI instance of USER32's DDEML and talks to
32-bit DDEML programs, to programs that handle the messages themselves
and to other 16-bit programs.

- The callback is 16-bit: `HDDEDATA CALLBACK(UINT type, UINT format,
  HCONV, HSZ, HSZ, HDDEDATA, DWORD, DWORD)`. With `XTYP_CONNECT` and
  `XTYP_WILDCONNECT` the first DWORD points to Win16's `CONVCONTEXT`
  (`cb`, `wFlags`, `wCountryID`, `iCodePage` as words, then `dwLangID`
  and `dwSecurity`: 16 bytes) for the length of the call.
- `DdeConnect` and `DdeConnectList` take that `CONVCONTEXT`;
  `DdeQueryConvInfo` fills Win16's `CONVINFO` (58 bytes: the handles as
  DWORDs, `wFmt`, `wType`, `wStatus`, `wConvst`, `wLastError` as words,
  the conversation list, the 16-bit `CONVCONTEXT`; no window handles),
  as much as the caller's `cb` holds.
- `DdeAccessData` returns a 16:16 pointer over the data (tiled selectors
  past 64 KiB) until `DdeUnaccessData` or `DdeFreeDataHandle`.
- `DdeClientTransaction` takes a far pointer to the data, or a data
  handle when the size is -1.
- Code pages other than `CP_WINANSI` are taken as `CP_WINANSI`.

Our choices: eight 16-bit instances at a time in the system, sixteen
data handles accessed at a time.

## Not done

- NetDDE, `DdeSetQualityOfService` beyond its answer, `CF_*` format
  conversions (data crosses as bytes, so a bitmap or metafile handle in
  a `DDEDATA` block means nothing to another process).
