# SPDX-License-Identifier: GPL-2.0-or-later
"""Generate a separate Win32 VXDWAIT guest with live x87 and FS checks."""
from pathlib import Path


HELPERS = r"""
/* 32-bit 486 FNSAVE image, with register contents in logical ST order. */
struct fpu_image {
    WORD cw, pad0, sw, pad1, tags;
    BYTE tail[18], st[8][10];
};
_Static_assert(sizeof(struct fpu_image) == 108, "486 FNSAVE layout");

static struct context {
    struct fpu_image original;
    DWORD self;
    WORD fs;
} contexts[2];
static DWORD slot;
static const WORD control[2] = { 0x077F, 0x0B7F }; /* down / up */
static const BYTE values[2][10] = {
    {0, 0, 0, 0, 0, 0, 0, 0x90, 0x00, 0xC0},  /* -2.25 */
    {0, 0, 0, 0, 0, 0, 0, 0xA0, 0xFF, 0x3F}   /* +1.25 */
};

static void init_contexts(void)
{
    DWORD status = 0x0E00;
    BYTE failed;
    __asm__ volatile("int $0x31; setc %1" : "+a"(status), "=qm"(failed) :: "cc", "memory");
    require(!failed && (status & 4));
    slot = TlsAlloc();
    require(slot != TLS_OUT_OF_INDEXES);
}

static WORD read_fs(void)
{
    WORD fs;
    __asm__ volatile("mov %%fs, %0" : "=r"(fs));
    return fs;
}

static DWORD read_self(void)
{
    DWORD self;
    __asm__ volatile("movl %%fs:0x18, %0" : "=r"(self) :: "memory");
    return self;
}

static int begin_context(unsigned i)
{
    struct context *c = &contexts[i];
    c->fs = read_fs();
    c->self = read_self();
    if (!c->fs || !c->self || TlsGetValue(slot) || !TlsSetValue(slot, c))
        return 0;
    __asm__ volatile("fnsave %0; fwait" : "=m"(c->original) :: "memory");
    __asm__ volatile("fldcw %0; fldt %1; fldt %2"
                     :: "m"(control[i]), "m"(values[1-i]), "m"(values[i]) : "memory");
    return 1;
}

/* Check the live state before any Win32 call. Keep both values loaded
 * through the next handoff. Round-to-nearest fails in either thread. */
static int check_context(unsigned i)
{
    struct context *c = &contexts[i];
    struct fpu_image observed;
    LONG rounded;
    __asm__ volatile("fistl %0; fnsave %1; fwait; frstor %1"
                     : "=m"(rounded), "=m"(observed) :: "memory");
    if (observed.cw != control[i] || rounded != (i ? 2 : -3) ||
        (observed.sw & 0x3800) != (6 << 11) || observed.tags != 0x0FFF)
        return 0;
    for (unsigned k = 0; k < 10; k++)
        if (observed.st[0][k] != values[i][k] || observed.st[1][k] != values[1-i][k])
            return 0;
    return read_fs() == c->fs && read_self() == c->self && TlsGetValue(slot) == c;
}

static void end_context(unsigned i)
{
    __asm__ volatile("frstor %0" :: "m"(contexts[i].original) : "memory");
}

"""


def prepare(guest):
    def splice(before, after):
        nonlocal guest
        if guest.count(before) != 1:
            raise ValueError("expected one VXDWAIT insertion point near " + before)
        guest = guest.replace(before, after)

    anchor = "static DWORD WINAPI signal_thread(void *arg)"
    splice(anchor, HELPERS + anchor)
    splice("""    if (!SetEvent(ready) || WaitForSingleObject(go, 5000) != WAIT_OBJECT_0)
        return 1;
    return !DeviceIoControl(peer, 3, NULL, 0, NULL, 0, &n, NULL);""",
           """    (void)arg;
    if (!begin_context(1))
        return 1;
    int ok = SetEvent(ready) && WaitForSingleObject(go, 5000) == WAIT_OBJECT_0 &&
             check_context(1) && DeviceIoControl(peer, 3, NULL, 0, NULL, 0, &n, NULL) &&
             check_context(1);
    end_context(1);
    return !ok;""")
    anchor = "    HANDLE t = CreateThread(NULL, 0, signal_thread, NULL, 0, NULL);"
    splice(anchor, "    init_contexts();\n    require(begin_context(0));\n" + anchor)
    anchor = '    debug_out("G10a thread ");'
    splice(anchor, """    require(contexts[0].self != contexts[1].self && contexts[0].fs != contexts[1].fs);
    require(check_context(0));
""" + anchor)
    splice("    DWORD result;", "    require(check_context(0));\n    DWORD result;")
    splice("    report(h, 1);", """    require(check_context(0));
    end_context(0);
    require(TlsFree(slot));
    report(h, 1);""")
    anchor = r'    debug_out(" signals=1 returns=1\r\n");'
    splice(anchor, anchor + "\n    require(!thread || r.source == 'P');")
    anchor = r'    debug_out("\r\nG10a done\r\n");'
    splice(anchor, r'    debug_out("\r\nG10a contexts PASS\r\nG10a done\r\n");')
    return guest


def main():
    root = Path(__file__).resolve().parents[3]
    guest = prepare((root / "tools/diskbg/vxdwait.c").read_text(encoding="utf-8"))
    guest = guest.replace('"../../tests/lib/guest.h"', '"lib/guest.h"')     # it is built elsewhere
    out = root / "build/vxdstack/peer/src/peer_x87.c"
    out.parent.mkdir(parents=True, exist_ok=True)
    if out.exists():
        if out.read_text(encoding="utf-8") != guest:
            raise SystemExit(f"stale copy: {out}")
        return
    with out.open("x", encoding="utf-8", newline="\n") as f:
        f.write(guest)


if __name__ == "__main__":
    main()
