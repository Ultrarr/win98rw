# SPDX-License-Identifier: GPL-2.0-or-later
"""Warm x87 check for the Win32 guest in the isolated 486 stack lab."""

HELPERS = r"""
/* The guest owns all x87 instructions. Check DPMI coprocessor status
 * first, as in W32TEST. No FPU means this particular test cannot pass. */
static void v14_require_fpu(void)
{
    DWORD status = 0x0E00;
    BYTE failed;
    __asm__ volatile("int $0x31; setc %1" : "+a"(status), "=qm"(failed) :: "cc", "memory");
    CHECK(!failed && (status & 4), "V14 needs x87");
}

/* The 32-bit 486 FNSAVE format has a 28-byte environment followed by
 * the eight 80-bit values in logical ST order. Leave the original state
 * in place before reporting a mismatch or returning to the caller. */
struct v14_image {
    WORD cw, pad0, sw, pad1, tags;
    BYTE tail[18], st[8][10];
};
_Static_assert(sizeof(struct v14_image) == 108, "486 FNSAVE layout");
static unsigned v14_checks;

static BOOL v14_warm(HANDLE device, char *buf, DWORD size, DWORD *bytes)
{
    static const BYTE values[2][10] = {
        {0, 0, 0, 0, 0, 0, 0, 0x90, 0x00, 0xC0},  /* -2.25 */
        {0, 0, 0, 0, 0, 0, 0, 0xC0, 0xFF, 0x3F}   /* +1.5 */
    };
    const WORD down = 0x077F;
    struct v14_image original, observed;
    LONG rounded;
    __asm__ volatile("fnsave %0; fwait" : "=m"(original) :: "memory");
    __asm__ volatile("fldcw %0; fldt %1; fldt %2"
                     :: "m"(down), "m"(values[1]), "m"(values[0]) : "memory");
    BOOL ok = DeviceIoControl(device, 1, "abcdef", 6, buf, size, bytes, NULL);
    /* FIST leaves ST(0) on the stack. Round-to-nearest would give -2. */
    __asm__ volatile("fistl %0; fnsave %1; fwait" : "=m"(rounded), "=m"(observed) :: "memory");
    __asm__ volatile("frstor %0" :: "m"(original) : "memory");
    CHECK(observed.cw == down && rounded == -3, "x87 rounding");
    CHECK((observed.sw & 0x3800) == (6 << 11) && observed.tags == 0x0FFF, "x87 stack");
    CHECK(same((const char *)observed.st, (const char *)values, sizeof values), "x87 values");
    v14_checks++;
    return ok;
}

"""


def prepare(guest):
    start = "void __stdcall start(void)"
    first = "    n = ~0u;"
    full = 'DeviceIoControl(a, 1, "abcdef", 6, buf, sizeof buf, &n, NULL)'
    short = 'DeviceIoControl(a, 1, "abcdef", 6, buf, 4, &n, NULL)'
    end = "    CHECK(!DeviceIoControl(a, 77,"
    for token, count in ((start, 1), (first, 1), (full, 2), (short, 1), (end, 1)):
        if guest.count(token) != count:
            raise ValueError("expected a negative DIOCTEST client near " + token)
    guest = guest.replace(start, HELPERS + start)
    guest = guest.replace(first, "    v14_require_fpu();\n" + first)
    guest = guest.replace(full, "v14_warm(a, buf, sizeof buf, &n)")
    guest = guest.replace(short, "v14_warm(a, buf, 4, &n)")
    return guest.replace(end, """    CHECK(v14_checks == 3, "x87 call count");
    note("V14 x87 calls=3 values=2 rounding=down restored=1");
""" + end)
