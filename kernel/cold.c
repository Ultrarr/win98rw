/* SPDX-License-Identifier: GPL-2.0-or-later
 * The pages a window's message needs, brought back before it is handled.
 *
 * With all memory taken, code of the system DLLs that nobody used for a
 * minute is gone. The next message that needs it (the taskbar's clock, say)
 * then read some twenty pages one after another inside USER32 and GDI32,
 * where no thread can be switched: the others stood still for half a second.
 *
 * So the kernel notes which pages were read inside the system DLLs while a
 * program's DispatchMessage worked (its key, USER32's mix of window and
 * message, lies in the TEB: W98RW_TEB_COLD). The next time that call is made,
 * USER32 first asks for them (W98RW_COLD_AHEAD), at its entry, where nothing
 * is held and others may run while the disk reads. It does that only if
 * sched_hint.cold has the key's bit, which it has only once pages had
 * to go: with enough memory a message costs one look at the hint page more.
 * A page noted for nothing, or a key of a process that ended, only costs a read. */
#include "kernel.h"
#include "dpmi.h"
#include "../common/vendor/process.h"

#define COLD_SETS 8                 /* our choice, as COLD_PAGES: the clock's new minute needs 50 */
#define COLD_PAGES 64
static struct set {
    u32 key, as, used;              /* key 0: free; used: when it was last looked at */
    u32 n;                          /* pages noted, the newest at at[(n - 1) % COLD_PAGES] */
    uptr at[COLD_PAGES];
} sets[COLD_SETS] LAZY(sets);
static u32 looks;
static int gone;                    /* pages had to go */

static struct set *find(u32 key, u32 as)
{
    for (u32 i = 0; i < COLD_SETS; i++)
        if (sets[i].key == key && sets[i].as == as)
            return &sets[i];
    return NULL;
}

static void publish(void)
{
    u32 bits = 0;
    for (u32 i = 0; i < COLD_SETS; i++)
        if (sets[i].key)
            bits |= W98RW_COLD_BIT(sets[i].key);
    sched_hint.cold = gone ? bits : 0;
}

/* swap.c: a page left the memory */
void cold_begin(void)
{
    if (!gone) {
        gone = 1;
        publish();
    }
}

/* cpu.c: the page at lin was read in the middle of the call key */
void cold_note(u32 key, u32 as, uptr lin)
{
    struct set *s = find(key, as);
    lin &= ~0xFFFu;
    if (!s) {
        s = &sets[0];
        for (u32 i = 0; i < COLD_SETS && s->key; i++)
            if (!sets[i].key || (int)(sets[i].used - s->used) < 0)
                s = &sets[i];
        s->key = key;
        s->as = as;
        s->n = 0;
        publish();
    }
    s->used = ++looks;
    for (u32 i = 0; i < s->n && i < COLD_PAGES; i++)
        if (s->at[i] == lin)
            return;
    s->at[s->n++ % COLD_PAGES] = lin;
}

/* Vendor API 32Dh: the pages noted for key. The caller may give its thread
 * up for each read; the call is then made again. */
void cold_ahead(struct regs *r, u32 key, u32 as)
{
    struct set *s = key ? find(key, as) : NULL;
    if (s) {
        s->used = ++looks;
        for (u32 i = 0; i < s->n && i < COLD_PAGES; i++)
            if (mm_bring(r, s->at[i]))
                return;             /* r is someone else now */
    }
    r->eax = 0;
}
