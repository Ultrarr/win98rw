/* A file read whole and expanded when COMPRESS.EXE packed it (SZDD,
 * docs/cleanroom/szdd.md), for LZ32 and VERSION.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SZDDFILE_H
#define SZDDFILE_H
#include "mini.h"

#define malloc mem_alloc_raw
#define free mem_free
#include "../../tools/drvinst/szdd.c"
#undef malloc
#undef free

enum { FILE_OK, FILE_READ, FILE_MEMORY, FILE_PACKED };  /* could not be read, no memory, packed badly */

/* the open file, of less than max bytes, from its start: *data is freed
 * with mem_free, *packed says that it was expanded */
static int read_expanded(HANDLE f, DWORD max, u8 **data, DWORD *len, int *packed)
{
    DWORD hi = 0, got, n = GetFileSize(f, &hi);
    if (n == INVALID_FILE_SIZE || hi || n >= max)
        return FILE_READ;
    u8 *b = mem_alloc_raw(n + 1);
    if (!b)
        return FILE_MEMORY;
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    if (!ReadFile(f, b, n, &got, NULL) || got != n) {
        mem_free(b);
        return FILE_READ;
    }
    if ((*packed = szdd_is(b, n))) {
        unsigned char *x;
        unsigned long xn;
        int bad = szdd_expand(b, n, &x, &xn);
        mem_free(b);
        if (bad)
            return FILE_PACKED;
        b = x;
        n = xn;
    }
    *data = b;
    *len = n;
    return FILE_OK;
}
#endif
