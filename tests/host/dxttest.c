/* The DXT1 to DXT5 block formats of DDRAW.DLL (w32/ddraw/dxt.c): known
 * blocks, what a block can hold exactly, and how far the encoder is off.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>
#include "../../w32/ddraw/dxt.h"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("dxttest: line %d: %s\n", __LINE__, #c); bad++; } } while (0)

static unsigned seed = 99;
static unsigned rnd(void) { return (seed = seed * 1103515245u + 12345u) >> 16 & 255; }

/* a random colour that 5-6-5 holds */
static unsigned colour(void)
{
    unsigned r = rnd() & 31, g = rnd() & 63, b = rnd() & 31;
    return 0xFF000000 | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
}

/* the mean squared error of a channel after compression */
static double loss(int kind, const unsigned px[16], int *worst_alpha)
{
    unsigned char b[16];
    unsigned out[16];
    long sum = 0;
    dxt_encode(kind, b, px);
    dxt_decode(kind, b, out);
    for (int i = 0; i < 16; i++) {
        int a = (int)(out[i] >> 24) - (int)(px[i] >> 24);
        a = a < 0 ? -a : a;
        if (a > *worst_alpha)
            *worst_alpha = a;
        for (int k = 0; k < 24; k += 8) {
            int d = (int)(out[i] >> k & 255) - (int)(px[i] >> k & 255);
            sum += d * d;
        }
    }
    return (double)sum / 48;
}

int main(void)
{
    unsigned px[16], out[16];
    unsigned char b[16];

    /* white and black with four colours, then with three */
    static const unsigned char four[8] = { 0xFF, 0xFF, 0, 0, 0xE4, 0xE4, 0xE4, 0xE4 };
    static const unsigned char three[8] = { 0, 0, 0xFF, 0xFF, 0xE4, 0xE4, 0xE4, 0xE4 };
    dxt_decode(1, four, px);
    CHECK(px[0] == 0xFFFFFFFF && px[1] == 0xFF000000 && px[2] == 0xFFAAAAAA && px[3] == 0xFF555555 && px[12] == px[0]);
    dxt_decode(1, three, px);
    CHECK(px[0] == 0xFF000000 && px[1] == 0xFFFFFFFF && px[2] == 0xFF7F7F7F && px[3] == 0);
    /* the other formats always have four colours */
    memset(b, 0xFF, 8);
    memcpy(b + 8, three, 8);
    dxt_decode(3, b, px);
    CHECK(px[2] == 0xFF555555 && px[3] == 0xFFAAAAAA);
    /* alpha ramps (SE's rounding) and explicit alpha */
    static const unsigned char ramp6[8] = { 189, 176, 0x88, 0xC6, 0xFA, 0x88, 0xC6, 0xFA };
    static const unsigned char ramp4[8] = { 176, 189, 0x88, 0xC6, 0xFA, 0x88, 0xC6, 0xFA };
    static const int want6[8] = { 189, 176, 187, 185, 183, 182, 180, 178 }, want4[8] = { 176, 189, 179, 181, 184, 187, 0, 255 };
    memcpy(b, ramp6, 8);
    dxt_decode(5, b, px);
    memcpy(b, ramp4, 8);
    dxt_decode(5, b, out);
    for (int i = 0; i < 16; i++)
        CHECK((int)(px[i] >> 24) == want6[i % 8] && (int)(out[i] >> 24) == want4[i % 8]);
    for (int i = 0; i < 8; i++)
        b[i] = (unsigned char)(i * 2 | (i * 2 + 1) << 4);
    dxt_decode(3, b, px);
    dxt_decode(2, b, out);
    for (int i = 0; i < 16; i++)
        CHECK((int)(px[i] >> 24) == i * 17 && (out[i] & 255) <= out[i] >> 24);

    CHECK(dxt_bytes(1, 32, 16) == 256 && dxt_bytes(5, 32, 16) == 512 && dxt_bytes(1, 1, 1) == 8 && dxt_bytes(3, 5, 4) == 32);

    /* what a block can hold comes back as it was: two colours, a ramp of
     * a decoded block, transparent pixels, 4-bit alpha */
    for (int n = 0; n < 2000; n++) {
        unsigned c[2] = { colour(), colour() };
        for (int i = 0; i < 16; i++)
            px[i] = c[rnd() & 1];
        dxt_encode(1, b, px);
        dxt_decode(1, b, out);
        CHECK(!memcmp(px, out, sizeof px));
        for (int i = 0; i < 16; i++)
            px[i] = rnd() & 1 ? c[rnd() & 1] : 0;
        dxt_encode(1, b, px);
        dxt_decode(1, b, out);
        CHECK(!memcmp(px, out, sizeof px));
        for (int i = 0; i < 16; i++)
            px[i] = (c[i & 1] & 0xFFFFFF) | (rnd() & 15) * 17u << 24;
        dxt_encode(3, b, px);
        dxt_decode(3, b, out);
        CHECK(!memcmp(px, out, sizeof px));
    }
    for (int kind = 1; kind <= 5; kind++) {
        memset(px, 0, sizeof px);
        dxt_encode(kind, b, px);
        dxt_decode(kind, b, out);
        CHECK(!memcmp(px, out, sizeof px));
    }

    /* smooth blocks lose little */
    double total = 0, most = 0;
    int alpha = 0, unused = 0;
    for (int n = 0; n < 4000; n++) {
        int base[4], dx[4], dy[4];
        for (int k = 0; k < 4; k++) {
            base[k] = 64 + (int)rnd() / 2;
            dx[k] = (int)rnd() % 17 - 8;
            dy[k] = (int)rnd() % 17 - 8;
        }
        for (int i = 0; i < 16; i++) {
            px[i] = 0;
            for (int k = 0; k < 4; k++)
                px[i] = px[i] << 8 | (unsigned)(base[k] + dx[k] * (i % 4) + dy[k] * (i / 4));
        }
        double e = loss(5, px, &alpha);
        total += e;
        most = e > most ? e : most;
        for (int i = 0; i < 16; i++)
            px[i] |= 0xFF000000;
        loss(1, px, &unused);
    }
    printf("dxttest: mean squared error %.1f, at most %.1f, alpha at most %d off\n", total / 4000, most, alpha);
    CHECK(total / 4000 < 40 && alpha <= 5);
    CHECK(!unused);
    if (!bad)
        printf("dxttest: PASS\n");
    return bad != 0;
}
