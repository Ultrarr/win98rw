/* KERNEL32.DLL for win98rw: DOS VMs for the GUI (the MS-DOS Prompt window)
 * and display ownership, as thin wrappers around the kernel's INT 2Fh
 * AH=D9h functions (kernel/vm.c). Our own exports, W98RW_*; programs find
 * them with GetProcAddress, so either side can come first.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

static u32 d9(u32 ax, u32 bx, u32 cx, u32 dx, u32 si, void *di, u32 *ax_out, u32 *bx_out, u32 *cx_out)
{
    u8 cf;
    __asm__ volatile("push %%es\n push %%ds\n pop %%es\n int $0x2f\n pop %%es"
                     : "=@ccc"(cf), "+a"(ax), "+b"(bx), "+c"(cx), "+d"(dx), "+S"(si), "+D"(di)
                     : : "memory");
    if (ax_out) *ax_out = ax;
    if (bx_out) *bx_out = bx;
    if (cx_out) *cx_out = cx;
    return cf;
}

/* d9 for the answer in AX (a count): 0 if it failed */
static u32 d9_count(u32 ax, u32 bx, u32 cx, u32 dx, void *di)
{
    u32 n;
    return d9(ax, bx, cx, dx, 0, di, &n, NULL, NULL) ? 0 : n;
}

/* d9 for n bytes at p put into the VM: how many it took */
static u32 d9_put(u32 ax, u32 vm, const void *p, u32 n)
{
    u32 took;
    return d9(ax, vm, n, 0, (u32)p, NULL, NULL, NULL, &took) ? 0 : took;
}

/* The GUI takes the display (on) or gives it up. fb/size: its frame
 * buffer, mapped to a scratch page while a DOS VM has the screen. */
EXPORT BOOL WINAPI W98RW_DisplayOwner(BOOL on, void *fb, DWORD size)
{
    BOOL ok = !d9(0xD909, 0, on ? 1 : 0, (u32)fb, fb ? size : 0, NULL, NULL, NULL, NULL);
    con_display(on);
    return ok;
}

/* Select the depth returned by VDD to a Win16 display driver. */
EXPORT BOOL WINAPI W98RW_DisplayDepth(DWORD bpp)
{
    return !d9(0xD917, 0, bpp, 0, 0, NULL, NULL, NULL, NULL);
}

/* Select the resolution and depth returned by VDD to a Win16 display
 * driver (ReEnable reads them). bpp 0: the boot mode again. */
EXPORT BOOL WINAPI W98RW_DisplayMode(DWORD w, DWORD h, DWORD bpp)
{
    if (w > 0xFFFF || h > 0xFFFF)
        return FALSE;
    return !d9(0xD917, 0, bpp, bpp ? h << 16 | w : 0, 0, NULL, NULL, NULL, NULL);
}

/* Events for the display owner (poll them when idle): 1 the screen is yours
 * again (set your mode, repaint), 2 VM *vm wants full screen (set text mode
 * 3, then W98RW_DosVmFullScreen), 4 a DOS window's VM ended, 8 a VM went
 * full screen. *focus: the VM on the screen. */
EXPORT DWORD WINAPI W98RW_DisplayEvents(LPDWORD vm, LPDWORD focus)
{
    u32 ax, bx, cx;
    if (d9(0xD90A, 0, 0, 0, 0, NULL, &ax, &bx, &cx))
        return 0;
    if (vm) *vm = bx & 0xFFFF;
    if (focus) *focus = cx & 0xFFFF;
    return ax & 0xFFFF;
}

/* A DOS VM's text screen: a 16-byte header (mode, columns, rows, flags 1
 * text 2 full screen 4 changed 8 in a window 10h waits for full screen,
 * cursor column/row, cursor start/end line, start offset, VM id, mouse
 * flags: 1 a program uses INT 33h, 2 its cursor is shown, then a count
 * that changes with the titles, W98RW_DosVmTitles; flag 20h: a
 * graphics mode shown in the window, W98RW_DosVmGraphics; 40h a program
 * ended soon after it got no VCPI; 80h starts a Windows program, W98RW_DosVmWinRequest) and the
 * character/attribute pairs. Bytes stored, 0 if there is no such VM. */
EXPORT DWORD WINAPI W98RW_DosVmScreen(DWORD vm, LPVOID buf, DWORD size)
{
    return d9_count(0xD906, vm, size, 0, buf);
}

/* Keys (set 1 scan codes, make and break) for a DOS VM; how many it took. */
EXPORT DWORD WINAPI W98RW_DosVmKeys(DWORD vm, const BYTE *codes, DWORD n)
{
    return d9_put(0xD907, vm, codes, n);
}

/* The mouse over a DOS window: the pointer at x, y in the window's client
 * area (pixels), cell = the character cell's width | height << 8, buttons
 * (bit 0 left, 1 right, 2 middle) | wheel notches << 8 (signed, toward the
 * user positive). The VM's INT 33h (kernel/vmouse.c) sees it. */
EXPORT BOOL WINAPI W98RW_DosVmMouse(DWORD vm, int x, int y, DWORD buttons, DWORD cell)
{
    return !d9(0xD90B, vm, (u32)x, (u32)y, buttons, (void *)cell, NULL, NULL, NULL);
}

/* The picture of a DOS window's VM in a graphics mode (screen header flag
 * 20h): a 16-byte header (mode, memory layout, width and height as words,
 * changed, character height), the DAC (256 x R, G, B, 6 bits each) and a
 * byte per pixel, a DAC index, top line first. only_changed: just the
 * header when nothing changed. Bytes stored, 0 if not in such a mode. */
EXPORT DWORD WINAPI W98RW_DosVmGraphics(DWORD vm, LPVOID buf, DWORD size, BOOL only_changed)
{
    return d9_count(0xD90E, vm, size, only_changed ? 1 : 0, buf);
}

/* Characters (OEM code page) into a DOS VM's keyboard buffer, as typed;
 * how many it took (the BIOS buffer holds 15). */
EXPORT DWORD WINAPI W98RW_DosVmPaste(DWORD vm, const BYTE *text, DWORD n)
{
    return d9_put(0xD90C, vm, text, n);
}

/* A DOS VM whose program ended soon after it got no VCPI (screen header
 * flag 40h): end = FALSE clears the flag, TRUE also ends the VM (the
 * program is to run without the desktop). */
EXPORT BOOL WINAPI W98RW_DosVmVcpi(DWORD vm, BOOL end)
{
    return !d9(0xD90F, vm, end ? 1 : 0, 0, 0, NULL, NULL, NULL, NULL);
}

/* A Windows program a DOS window's VM starts (screen header flag 80h:
 * INT 21h AX=4B00h of a PE or NE file, or START.COM; kernel/winexec.c).
 * buf gets a word of flags (1 the VM waits until it ends, 2 a command
 * line for the shell: a document or a program by name, then arguments,
 * 4 from INT 21h, F0h START's window: 10h minimized, 20h maximized, 30h
 * restored), then the program, its arguments and the VM's current
 * folder, each ended by a zero. Bytes stored, 0 if it asks for nothing. */
EXPORT DWORD WINAPI W98RW_DosVmWinRequest(DWORD vm, LPVOID buf, DWORD size)
{
    return d9_count(0xD910, vm, size, 0, buf);
}

/* The titles a DOS VM's programs set (INT 2Fh AX=168Eh, as in a Windows
 * 98 DOS box): the program's, then the VM's, each ended by a zero, empty
 * when not set. The screen header's byte 12 changes when one does.
 * Bytes stored, 0 if there is no such VM or buf is too small. */
EXPORT DWORD WINAPI W98RW_DosVmTitles(DWORD vm, LPVOID buf, DWORD size)
{
    return d9_count(0xD914, vm, size, 0, buf);
}

/* The DOS programs' clipboard (INT 2Fh AX=17xxh, kernel/vmclip.c,
 * docs/cleanroom/dosclip.md). DosClipGet: what DOS programs changed, as
 * a list (word format, doubleword size, bytes; a word 0 ends it); the
 * answer is the list's size, copied and taken only when it fits; 0 when
 * nothing changed. DosClipPut: the desktop's formats, the same list;
 * FALSE while a DOS change waits to be taken or a program has it open. */
EXPORT DWORD WINAPI W98RW_DosClipGet(LPVOID buf, DWORD size)
{
    u32 dx = 0, ax = 0xD915, bx = 0, si = 0;
    __asm__ volatile("push %%es\n push %%ds\n pop %%es\n int $0x2f\n pop %%es"
                     : "+a"(ax), "+b"(bx), "+c"(size), "+d"(dx), "+S"(si), "+D"(buf)
                     : : "memory", "cc");
    return dx;
}

EXPORT BOOL WINAPI W98RW_DosClipPut(LPCVOID list, DWORD size)
{
    return !d9(0xD916, 0, size, 0, (u32)list, NULL, NULL, NULL, NULL);
}

/* The answer to it: error 0 (the program started, or ended if the VM
 * waited for it) or a DOS error code; code: its exit code. */
EXPORT BOOL WINAPI W98RW_DosVmWinDone(DWORD vm, DWORD error, DWORD code)
{
    return !d9(0xD911, vm, error & 0xFFFF, code, 0, NULL, NULL, NULL, NULL);
}

/* Full screen or back into the window. The screen must be in text mode 3,
 * or, for a VM in a graphics mode in its window, in that mode (the BIOS's
 * mode set without clearing, AL bit 7). */
EXPORT BOOL WINAPI W98RW_DosVmFullScreen(DWORD vm, BOOL full)
{
    return !d9(0xD908, vm, full ? 1 : 0, 0, 0, NULL, NULL, NULL, NULL);
}

/* Ask the display owner (USER32) to put a DOS window's VM full screen,
 * as Alt+Enter does: it sees event 2, sets text mode 3 (or the VM's
 * graphics mode) and calls
 * W98RW_DosVmFullScreen. The VM waits until then. */
EXPORT BOOL WINAPI W98RW_DosVmRequestFullScreen(DWORD vm)
{
    return !d9(0xD908, vm, 2, 0, 0, NULL, NULL, NULL, NULL);
}

/* A new DOS VM running a program (NULL: COMSPEC, the command shell) with
 * an argument line. It starts in the background; for the display owner it
 * is a DOS window. Returns its VM id, 0 on failure. The VM is a copy of
 * this program's real-mode side (W32RUN); a real-mode stub in the DOS
 * transfer buffer (dosvm.asm) creates it and, in the new VM, gives back
 * W32RUN's memory, runs the program and ends the VM when the program
 * ends. */
#include "dosvmstub.h"
#define VM_IDS 16                   /* the kernel's ids are below (MAX_VMS) */
static u32 vm_owner[VM_IDS];        /* the id of the process that created the VM, 0 none */

/* hosted: W98RW_DosVmRun's */
static DWORD vm_create(LPCSTR program, LPCSTR args, int hosted)
{
    char path[128];
    cwd_sync();                     /* the new machine starts in the caller's directory */
    if (!program || !*program) {
        if (!GetEnvironmentVariableA("COMSPEC", path, sizeof path))
            strcpy_(path, "C:\\COMMAND.COM");
    } else {
        u32 n = strlen(program);
        if (n >= sizeof path)
            return 0;
        memcpy(path, program, n + 1);
    }
    u32 alen = args ? strlen(args) : 0;
    if (alen > 125)
        return 0;

    /* DOSPRMPT's environment goes with the program: windir, TEMP (DOS setup
     * programs look the Windows folder up there), the system's variables
     * when a program started it (dos_window in start.c); one that does not
     * fit: W32RUN's */
    enum { ENVMAX = 0x1000, HDR = 0x270 };
    u32 envn = 0;
    char *es = GetEnvironmentStringsA();
    if (es) {
        while (es[envn] || es[envn + 1])
            envn++;
        envn += 2;
        if (envn > ENVMAX)
            envn = 0;
    }
    u32 blk = HDR + ((envn + 15) & ~15u);

    /* at the end of the transfer buffer: stub, path, tail, FCB, block,
     * environment; the new VM uses them at offset MOVED of W32RUN's
     * segment */
    u8 *b = xb + XB_DATA - blk;
    u16 base = xb_off(b);
    memset(b, 0, blk);
    if (envn)
        memcpy(b + HDR, es, envn);
    if (es)
        FreeEnvironmentStringsA(es);
    memcpy(b, dosvm_stub, sizeof dosvm_stub);
    enum { PATH = 0x140, TAIL = 0x1C0, FCB = 0x240, PB = 0x250, KEEPW = 0x260, ENVP = 0x262,
           SIZE = 0x264, HOSTED = 0x266, MOVED = 0x100 };
    *(u16 *)(b + KEEPW) = (u16)((MOVED + blk) / 16 + 0x20);   /* and a 512-byte stack */
    *(u16 *)(b + ENVP) = envn ? (MOVED + HDR) / 16 : 0;
    *(u16 *)(b + SIZE) = (u16)blk;
    *(u16 *)(b + HOSTED) = (u16)hosted;
    _Static_assert(sizeof dosvm_stub <= PATH, "dosvm.asm runs into its data");
    u16 o_tail = MOVED + TAIL, o_fcb = MOVED + FCB;
    /* the environment the stub gives back to W32RUN's PSP (the stub's
     * last word, envseg in dosvm.asm) */
    b[sizeof dosvm_stub - 2] = (u8)boot.envseg;
    b[sizeof dosvm_stub - 1] = (u8)(boot.envseg >> 8);
    memcpy(b + PATH, path, strlen(path) + 1);
    u8 *t = b + TAIL;
    t[0] = (u8)(alen ? alen + 1 : 0);
    if (alen) {
        t[1] = ' ';
        memcpy(t + 2, args, alen);
    }
    t[1 + (alen ? alen + 1 : 0)] = '\r';
    memset(b + FCB, 0, 16);
    u16 *pb = (u16 *)(b + PB);
    pb[0] = 0;                      /* inherit: the stub put the segment back in PSP:2Ch */
    pb[1] = o_tail; pb[2] = boot.rmseg;
    pb[3] = o_fcb; pb[4] = boot.rmseg;
    pb[5] = o_fcb; pb[6] = boot.rmseg;

    struct rm *r = (struct rm *)(xb + XB_DATA);
    memset(r, 0, sizeof *r);
    r->cs = boot.rmseg;
    r->ip = base;
    r->ds = r->es = boot.rmseg;
    u32 cf;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf) : "a"(0x0301), "b"(0), "c"(0), "D"(r)
                     : "memory", "cc", "edx", "esi");
    if (cf || (r->flags & 1) || !(r->eax & 0xFFFF))
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    u32 vm = r->eax & 0xFFFF;
    if (vm < VM_IDS)
        vm_owner[vm] = cur->pid;
    return vm;
}

EXPORT DWORD WINAPI W98RW_DosVmCreate(LPCSTR program, LPCSTR args) { return vm_create(program, args, 0); }

/* The same for the process that a program started to run a DOS program
 * (dos_window in start.c): the program waits until W98RW_DosVmServe is
 * called for the VM, and has this process's standard handles. While other
 * DOS machines leave no room for one more, it waits for one to end. */
#define ROOM_MS 15000                   /* our choice: so long */
EXPORT DWORD WINAPI W98RW_DosVmRun(LPCSTR program, LPCSTR args)
{
    u32 vm, t0 = GetTickCount();
    while (!(vm = vm_create(program, args, 1))) {
        u32 n = 0;
        if (d9(0xD903, 0, 0, 0, 0, NULL, NULL, &n, NULL) || (n & 0xFFFF) < 2 || GetTickCount() - t0 > ROOM_MS)
            return 0;
        Sleep(50);
    }
    return vm;
}

void dosvm_disown(u32 vm)
{
    if (vm < VM_IDS)
        vm_owner[vm] = 0;
}

/* Process p ends (NULL: all do): the DOS VMs it created have no window any
 * more, and nobody else could end them. One that ended before is not there,
 * or is another process's by now. */
void dosvm_proc_end(const struct proc *p)
{
    for (u32 vm = 0; vm < VM_IDS; vm++)
        if (vm_owner[vm] && (!p || vm_owner[vm] == p->pid)) {
            vm_owner[vm] = 0;
            d9(0xD918, vm, 0, 0, 0, NULL, NULL, NULL, NULL);
        }
}
