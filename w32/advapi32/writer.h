/* One writer for the shared registry files. KERNEL32 lets a new
 * thread take a critical section whose owner has ended. Its usual
 * recursion is not safe here: an idle callback would reuse the same
 * temporary file while the first save is still writing it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef REG_WRITER_H
#define REG_WRITER_H

static int take_writer(CRITICAL_SECTION *cs)
{
    if (!TryEnterCriticalSection(cs))
        return 0;
    if (cs->RecursionCount == 1)
        return 1;
    LeaveCriticalSection(cs);
    return 0;
}

#endif
