/* WINMM: MCI device IDs. Windows 98 SE gives every open device, of any
 * type and in any process, the lowest ID from 1 that no open device has
 * (MCIPROBE, docs/testing/sound.md): cdaudio, waveaudio and the
 * sequencer opened in turn are 1, 2, 3; after closing 1 the next open is
 * 1 again; a second process opening a device while the first holds 1 to
 * 5 gets 6. WINMM's data is shared by all processes, so one table here
 * serves the sequencer and wave audio (mciseq.c), cdaudio (mcicda.c) and
 * the devices of installable drivers (mcidrv.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "mci.h"

static volatile LONG used[MCI_MAX_ID + 1];  /* [id]: nonzero while open */

MCIDEVICEID mci_id_new(void)
{
    for (int i = 1; i <= MCI_MAX_ID; i++)
        if (!used[i] && !InterlockedCompareExchange((LONG *)&used[i], 1, 0))
            return (MCIDEVICEID)i;
    return 0;
}

void mci_id_free(MCIDEVICEID id)
{
    if (id && id <= MCI_MAX_ID)
        InterlockedExchange((LONG *)&used[id], 0);
}
