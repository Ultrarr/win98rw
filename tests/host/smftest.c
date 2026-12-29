/* Parse the same SMF with every allocation failed in turn.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Only the event fields used by the parser, without COM. */
#define MINI_H
#define DMIME_INT_H
typedef uint8_t u8;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int MUSIC_TIME;
typedef int HRESULT;
typedef struct { MUSIC_TIME lTime; double dblTempo; } DMUS_IO_TEMPO_ITEM;
typedef struct { MUSIC_TIME lTime; u8 bBeatsPerMeasure, bBeat; u16 wGridsPerBeat; } DMUS_IO_TIMESIGNATURE_ITEM;
enum { S_OK, E_OUTOFMEMORY, DMUS_E_INVALIDFILE, DMUS_E_UNSUPPORTED_STREAM, DMUS_PPQ = 768 };

static int calls, fail_at, live;
static void *mem_grow(void *p, u32 n)
{
    if (++calls == fail_at)
        return NULL;
    if (!p)
        live++;
    return p ? realloc(p, n) : calloc(1, n ? n : 1);
}
static void *mem_alloc(u32 n) { return mem_grow(NULL, n); }
static void mem_free(void *p)
{
    if (p)
        live--;
    free(p);
}

#include "../../w32/lib/bytes.h"
#include "../../w32/dm/events.h"
#include "../../w32/dm/smf.c"

/* Track one starts later in time, but is stored first. */
static void check_order(void)
{
    static const u8 file[] = {
        'M','T','h','d', 0,0,0,6, 0,1, 0,2, 3,0,
        'M','T','r','k', 0,0,0,27,
        9,0xff,0x51,3,7,0xa1,0x20, 0,0xff,0x58,4,4,2,24,8,
        0,0xf0,2,1,0xf7, 0,0xb0,0,7, 0,0xc0,12,
        'M','T','r','k', 0,0,0,32,
        1,0xff,0x51,3,7,0xa1,0x20, 0,0xff,0x58,4,3,2,24,8,
        0,0xf0,2,2,0xf7, 0,0x90,0,1, 1,0xc0,5, 7,0xf0,2,3,0xf7
    };
    struct smf result;
    for (fail_at = 1; ; fail_at++) {
        calls = 0;
        HRESULT hr = smf_parse(file, sizeof file, &result);
        if (hr == S_OK) {
            assert(calls < fail_at);
            break;
        }
        assert(hr == E_OUTOFMEMORY && calls >= fail_at && !live);
    }
    assert(result.l[TK_TEMPO].n == 2 && result.l[TK_SIG].n == 2 && result.l[TK_SYSEX].n == 3);
    DMUS_IO_TEMPO_ITEM *tempo = result.l[TK_TEMPO].p;
    DMUS_IO_TIMESIGNATURE_ITEM *sig = result.l[TK_SIG].p;
    struct sysx *sx = result.l[TK_SYSEX].p;
    assert(tempo[0].lTime == 1 && tempo[1].lTime == 9);
    assert(sig[0].lTime == 1 && sig[0].bBeatsPerMeasure == 3 && sig[1].lTime == 9);
    assert(sx[0].mt == 1 && sx[1].mt == 9 && sx[2].mt == 9);
    assert(sx[0].data[1] == 2 && sx[1].data[1] == 1 && sx[2].data[1] == 3);
    struct sevt *ev = result.l[TK_SEQ].p;
    assert(result.l[TK_SEQ].n == 5 && ev[0].patch && !ev[0].b1 && !ev[0].mt);
    assert(ev[1].mt == 1 && ev[2].patch && ev[2].mt == 2 && ev[2].b1 == 5);
    assert(ev[2].msb == 0 && ev[4].mt == 9 && ev[4].patch && ev[4].msb == 7);
    free_sysex(sx, result.l[TK_SYSEX].n);
    for (int i = 0; i < TK_KINDS; i++)
        mem_free(result.l[i].p);
    assert(!live);
}

int main(void)
{
    /* A time signature, tempo, two SysEx events and 64 channel
     * controls. A note on a fresh channel forces a default patch. */
    static const u8 head[] = {
        'M','T','h','d', 0,0,0,6, 0,0, 0,1, 3,0,
        'M','T','r','k', 0,0,0,0,
        0,0xff,0x58,4,4,2,24,8, 0,0xff,0x51,3,7,0xa1,0x20,
        0,0xf0,1,0xf7, 0,0xf0,1,0xf7
    };
    u8 file[400] = { 0 };
    memcpy(file, head, sizeof head);
    u32 pos = sizeof head;
    for (int i = 0; i < 64; i++, pos += 4)
        file[pos + 1] = 0xb0;
    file[pos + 1] = 0x91;
    file[pos + 3] = 1;
    pos += 4;
    file[20] = (pos - 22) >> 8;
    file[21] = (u8)(pos - 22);

    struct smf result;
    for (fail_at = 1; ; fail_at++) {
        calls = 0;
        HRESULT hr = smf_parse(file, pos, &result);
        if (hr == S_OK) {
            assert(calls < fail_at && calls >= 10);
            break;
        }
        assert(hr == E_OUTOFMEMORY && calls >= fail_at && !live);
        for (int i = 0; i < TK_KINDS; i++)
            assert(!result.l[i].p && !result.l[i].n);
    }
    assert(result.l[TK_SEQ].n == 66 && result.l[TK_SYSEX].n == 2);
    assert(result.l[TK_TEMPO].n == 1 && result.l[TK_SIG].n == 1);
    free_sysex(result.l[TK_SYSEX].p, result.l[TK_SYSEX].n);
    for (int i = 0; i < TK_KINDS; i++)
        mem_free(result.l[i].p);
    assert(!live);
    memset(file + 4, 0xff, 4);
    assert(smf_parse(file, pos, &result) == DMUS_E_INVALIDFILE);
    int failures = fail_at - 1;
    check_order();
    printf("smftest: %d allocation failures and format 1 ordering, PASS\n", failures + fail_at - 1);
    return 0;
}
