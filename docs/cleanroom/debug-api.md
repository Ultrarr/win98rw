# The Win32 debugging API (KERNEL32)

What a debugger written for Windows 98 expects from KERNEL32, and what
win98rw does (`w32/kernel32/debug.c`, the kernel's vendor API 324h in
`kernel/dpmi.c`, the test `tests/dbgtest.c`). Written from public
documentation only; where it says nothing, the choice is ours and marked
so.

Sources:

- The Win32 SDK documentation of the debugging functions and structures
  ("Debugging Functions", "Debugging Events", `DEBUG_EVENT` and the
  `*_DEBUG_INFO` structures, `CreateProcess` flags `DEBUG_PROCESS` and
  `DEBUG_ONLY_THIS_PROCESS`, `WaitForDebugEvent`, `ContinueDebugEvent`,
  `DebugActiveProcess`, `ReadProcessMemory`, `WriteProcessMemory`,
  `GetThreadContext`, `SetThreadContext`, `OutputDebugString`,
  `IsDebuggerPresent`, `DebugBreak`), as in the Platform SDK of 1998-2001.
- Microsoft Knowledge Base Q138786 ("Just-In-Time Debugging Launches Wrong
  Debugger"): on Windows 95 the just-in-time debugger is set in WIN.INI
  only, `[AeDebug]` with `Debugger=` (a command line with two `%ld`) and
  `Auto=`; Q103861 for the meaning of the two numbers (the process id and
  an event the debugger signals once it is attached).
- The headers (`winbase.h`, `winnt.h`) for the structures and constants.
- Wine's conformance test `dlls/kernel32/tests/debugger.c` for the order
  of events a debugger sees.

## 1. Who debugs what

- `CreateProcess` with `DEBUG_PROCESS` or `DEBUG_ONLY_THIS_PROCESS`: the
  calling **thread** debugs the new process. With `DEBUG_PROCESS` (and not
  `DEBUG_ONLY_THIS_PROCESS`) the processes it starts are debugged by the
  same thread too, and theirs, and so on.
- `DebugActiveProcess(pid)`: the calling thread debugs a running process.
  It fails for the caller's own process, for a process that already has a
  debugger, and (our choice, as both would stop) for the process of the
  caller's own debugger, and for an id that names no running process
  (`ERROR_INVALID_PARAMETER`; the others `ERROR_ACCESS_DENIED`).
- Windows 98 has no way to stop debugging (`DebugActiveProcessStop` and
  `DebugSetProcessKillOnExit` are Windows XP's): when the debugger thread
  ends, every process it debugs ends too. Our choice of exit code:
  `STATUS_DEBUGGER_INACTIVE` (C0000354h), the code later Windows uses.
- `IsDebuggerPresent` is TRUE in a process that has a debugger.

## 2. Events

A debug event is a `DEBUG_EVENT`: the code, the process and thread id, and
the information of that kind. A thread that has an event to report stops,
and with it every other thread of its process, until the debugger has
taken the event (`WaitForDebugEvent`) and let it go
(`ContinueDebugEvent`). A debugger gets the events of one process one at a
time: the next only after the last is continued.

| Event | When | Information |
|---|---|---|
| `CREATE_PROCESS_DEBUG_EVENT` | the program's image is mapped, before anything else | `hFile` (may be NULL: ours is), `hProcess` and `hThread` (new handles that belong to the debugger, which closes them), `lpBaseOfImage`, `lpThreadLocalBase` (the thread's TIB), `lpStartAddress` (the program's entry point), `lpImageName`, `fUnicode` |
| `LOAD_DLL_DEBUG_EVENT` | a DLL comes into the process: when it is mapped (a process's own DLL) or when the process first uses it (a DLL of the shared arena); KERNEL32 right after the process event | `hFile` (NULL), `lpBaseOfDll`, `lpImageName`, `fUnicode` |
| `UNLOAD_DLL_DEBUG_EVENT` | `FreeLibrary` takes a DLL out of the process (not when the process ends) | `lpBaseOfDll` |
| `CREATE_THREAD_DEBUG_EVENT` | a new thread's first step, before `DLL_THREAD_ATTACH` | `hThread` (the debugger's), `lpThreadLocalBase`, `lpStartAddress` |
| `EXIT_THREAD_DEBUG_EVENT` | a thread ends that is not the process's last | `dwExitCode` |
| `EXIT_PROCESS_DEBUG_EVENT` | the process ends (after its DLLs are detached), or another process ends it | `dwExitCode` |
| `EXCEPTION_DEBUG_EVENT` | an exception: first chance before any handler, last chance (`dwFirstChance` = 0) when none took it | the `EXCEPTION_RECORD` |
| `OUTPUT_DEBUG_STRING_EVENT` | `OutputDebugStringA` | `lpDebugStringData` (in the process's memory), `fUnicode` = 0, `nDebugStringLength` (with the 0) |

`lpImageName` is, as the SDK says, the address in the debugged process of
a pointer to the file name; it may be NULL. The debugger reads it with
`ReadProcessMemory`. Ours points to the full path (8.3 names), ANSI.

After `EXIT_PROCESS_DEBUG_EVENT` is continued the debugger is done with
the process.

### Starting a process for its debugger

The order: the process event, then KERNEL32, then the DLLs as the loader
maps them (their `DllMain` after each), then a breakpoint exception
(`EXCEPTION_BREAKPOINT`, first chance) in the first thread before the
program's entry point. Our choice: that breakpoint is reported by
KERNEL32 itself, not raised by an `INT 3`, so a debugger that passes it on
(`DBG_EXCEPTION_NOT_HANDLED`) does not end the process. Its address is
`DebugBreak`'s `INT 3` in KERNEL32.

### Attaching

`DebugActiveProcess` stops every thread of the process, and the debugger
gets, as if they had just happened: the process event (with the first
thread), a thread event for every other thread, a DLL event for KERNEL32,
the shared DLLs the process uses and its own DLLs, and a breakpoint
exception for the first thread. The threads go on when that breakpoint is
continued. Our choice: Windows NT breaks in with a new thread in the
process (`CreateRemoteThread`), which Windows 98 does not have; the
breakpoint here is reported without running anything in the process.

## 3. Exceptions

- First chance: before the frames on the thread's `FS:[0]` chain are
  asked. `DBG_CONTINUE`: the thread goes on at the exception's context,
  as the debugger may have changed it. `DBG_EXCEPTION_NOT_HANDLED`: the
  handlers are asked as without a debugger.
- With a debugger, `UnhandledExceptionFilter` asks nobody (not the
  program's filter of `SetUnhandledExceptionFilter`) and returns
  `EXCEPTION_CONTINUE_SEARCH`; the debugger then gets the last chance.
  `DBG_CONTINUE` goes on at the context; anything else ends the process
  with the exception code.
- While a thread is stopped in an exception, `GetThreadContext` and
  `SetThreadContext` of that thread (by the debugger) read and change the
  exception's context, the one it goes on from.
- `INT 3` (`CCh`, or `CDh 03h`) in a program's 32-bit code is
  `EXCEPTION_BREAKPOINT` (80000003h). `ExceptionAddress` is the
  instruction; our choice: the context's `Eip` is the instruction after
  it, so going on at the context does not run it again. `DebugBreak` is
  an `INT 3`: without a debugger it is an unhandled exception like any
  other.
- A single step (the trap flag a debugger sets with `SetThreadContext`)
  is `EXCEPTION_SINGLE_STEP` (80000004h) at the next instruction.

## 4. Memory of another process

`ReadProcessMemory(hProcess, address, buffer, n, &done)` and
`WriteProcessMemory` work on any process the handle names (from
`CreateProcess`, `OpenProcess` or a debug event), not only the caller's
own. The copy stops at the first page that is not there (or not writable,
for a write): the call fails with `ERROR_NOACCESS` and `done` says how far
it got (our choice of error). A handle that is no process: 
`ERROR_INVALID_HANDLE`; a process that has ended: `ERROR_ACCESS_DENIED`.

Vendor API 324h (ours) does the copy in the kernel: ECX bytes between
address space EBX and the caller's, from ESI to EDI (EDX = 0: ESI is in
EBX's space; EDX = 1: EDI is), page by page through a buffer of the
kernel's; ECX returns the bytes copied.

## 5. Just-in-time debugging

When an exception has no handler, no filter of the program's took it and
the process has no debugger, Windows 95/98 looks at WIN.INI:

    [AeDebug]
    Debugger=C:\TOOLS\DEBUGGER.EXE -p %ld -e %ld
    Auto=1

With `Auto=1` KERNEL32 makes an event, starts the debugger with the
command line formatted with the process id and the event's handle, and
waits until the debugger sets the event (it has attached) or ends. If it
attached, the exception goes on to it as its last chance (section 3). With
`Auto=0` Windows 98 offers a "Debug" button in its error box; ours does
not have one yet (our choice: `Auto=0` means no debugger is started).
Windows NT keeps the same values in the registry
(`HKLM\Software\Microsoft\Windows NT\CurrentVersion\AeDebug`), which
Windows 98 does not read.

## 6. What is not there

- `hFile` of the process and DLL events is NULL (allowed by the SDK).
- Hardware breakpoints: `SetThreadContext` keeps DR0-DR7, but the kernel
  does not load them into the CPU for programs.
- `OutputDebugStringW` is a stub on Windows 98 and stays one.
- The `RIP_EVENT` is never sent.
