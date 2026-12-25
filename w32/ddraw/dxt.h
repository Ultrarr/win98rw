/* DDRAW.DLL for win98rw: the DXT1 to DXT5 block formats (dxt.c). No
 * Windows headers: tests/host/dxttest.c builds it on the host.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_DXT_H
#define W98RW_DXT_H

/* A block holds 4x4 pixels, here as A8R8G8B8 row by row. The kind is the
 * format's digit, 1 to 5. In DXT2 and DXT4 the colour is already
 * multiplied by the alpha. */
static inline int dxt_block_bytes(int kind) { return kind == 1 ? 8 : 16; }
static inline int dxt_premultiplied(int kind) { return kind == 2 || kind == 4; }

/* Bytes of w x h pixels: whole blocks, without a pitch between the rows. */
static inline unsigned dxt_bytes(int kind, unsigned w, unsigned h)
{
    return (w + 3) / 4 * ((h + 3) / 4) * (unsigned)dxt_block_bytes(kind);
}

void dxt_decode(int kind, const unsigned char *block, unsigned px[16]);
void dxt_encode(int kind, unsigned char *block, const unsigned px[16]);

#endif
