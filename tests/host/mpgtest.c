/* MPGFILE's MPEG-1 decoders (w32/mpgfile, w32/lib/mpa.c) on the build machine, against
 * FFmpeg's decoding of the test files in tests/video as scripts/mkvideo.sh
 * cut it down into <name>.REF: the 8 x 8 block averages of every frame
 * and every 16th sample. Frames read out of order must equal the same
 * frames read in order. The inverse DCT against one in floating point.
 * Built twice, with the MMX code and without (mpgtest486).
 *   mpgtest <directory of the test files>
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../w32/mpgfile/mpg.h"
#include "../../w32/mpgfile/block.h"

#define BLOCK_TOL 3                     /* the IDCT's rounding, averaged */
#define PCM_TOL 4                       /* the synthesis filter's */

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", name, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static u32 damage;                      /* not 0: spoil a byte in about that many of what is read */
int mfile_read(struct mfile *f, u32 off, void *buf, u32 n)
{
    static u32 seed = 1;
    if (fseek(f->h, (long)off, SEEK_SET) != 0 || fread(buf, 1, n, f->h) != n)
        return 0;
    if (damage)
        for (u32 i = 0; i < n; i++) {
            seed = seed * 1103515245u + 12345u;
            if ((seed >> 8) % damage == 0)
                ((u8 *)buf)[i] = (u8)(seed >> 3);
        }
    return 1;
}

/* the frame in the other formats: the pixels of the 24-bit one, cut to their bits */
static int formats_agree(struct mfile *f, u32 k, const u8 *rgb)
{
    struct video *v = &f->v;
    u8 *d = malloc((size_t)video_line(v, YUV_32) * (size_t)v->h);
    int ok = 1;
    for (int out = YUV_555; out <= YUV_32; out++) {
        if (!video_frame(f, k, d, (enum yuv_out)out))
            ok = 0;
        for (int y = 0; ok && y < v->h; y++)
            for (int x = 0; x < v->w; x++) {
                const u8 *p = rgb + (u32)y * video_line(v, YUV_24) + (u32)x * 3, *q = d + (u32)y * video_line(v, (enum yuv_out)out);
                u32 want = p[0] | (u32)p[1] << 8 | (u32)p[2] << 16, got;
                if (out == YUV_555 || out == YUV_565) {
                    got = q[2 * x] | (u32)q[2 * x + 1] << 8;
                    want = out == YUV_555 ? (want >> 9 & 0x7C00) | (want >> 6 & 0x3E0) | (want >> 3 & 31)
                                          : (want >> 8 & 0xF800) | (want >> 5 & 0x7E0) | (want >> 3 & 31);
                } else if (out == YUV_24) {
                    got = q[3 * x] | (u32)q[3 * x + 1] << 8 | (u32)q[3 * x + 2] << 16;
                } else {
                    got = le32(q + 4 * x);
                }
                if (got != want)
                    ok = 0;
            }
    }
    free(d);
    return ok;
}

static u8 *load(const char *path, long *n)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = malloc((size_t)*n + 1);
    if (fread(b, 1, (size_t)*n, f) != (size_t)*n)
        *n = 0;
    fclose(f);
    return b;
}

static void test(const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    struct mfile *f = calloc(1, sizeof *f);
    f->h = fopen(path, "rb");
    CHECK(f->h, "cannot open %s", path);
    if (!f->h)
        return;
    fseek(f->h, 0, SEEK_END);
    f->fsize = (u32)ftell(f->h);
    snprintf(path, sizeof path, "%s/%.*s.REF", dir, (int)(strchr(name, '.') - name), name);
    long rn = 0;
    u8 *ref = load(path, &rn);
    CHECK(ref && rn >= 24 && !memcmp(ref, "MREF", 4), "no reference %s", path);
    if (!ref || rn < 24)
        return;
    int w = (int)le32(ref + 4), h = (int)le32(ref + 8), ch = (int)le32(ref + 16);
    u32 frames = le32(ref + 12), samples = le32(ref + 20);
    int bw = (w + 7) / 8, bh = (h + 7) / 8;
    const u8 *blocks = ref + 24;
    const u8 *pcm_ref = blocks + (size_t)frames * bw * bh * 3;

    CHECK(demux_open(f), "not MPEG-1");
    f->has_video = f->ves.size && video_index(f);
    f->has_audio = f->aes.size && audio_index(f);
    CHECK(f->has_video == (w > 0), "video: %d", f->has_video);
    CHECK(f->has_audio, "no audio");
    int worst = 0;
    if (f->has_video && w) {
        struct video *v = &f->v;
        CHECK(v->w == w && v->h == h && v->nframes == frames, "video %dx%d, %u frames; want %dx%d, %u", v->w, v->h, v->nframes, w, h,
              frames);
        u32 line = ((u32)w * 3 + 3) & ~3u, fsize = line * (u32)h;
        u8 *all = malloc((size_t)fsize * frames), *dib = malloc(fsize);
        for (u32 k = 0; k < frames && k < v->nframes; k++) {
            u8 *d = all + (size_t)k * fsize;
            CHECK(video_frame(f, k, d, YUV_24), "frame %u", k);
            /* block averages of the DIB (bottom-up BGR) */
            for (int by = 0; by < bh; by++)
                for (int bx = 0; bx < bw; bx++) {
                    int s[3] = { 0, 0, 0 }, c = 0;
                    for (int y = by * 8; y < by * 8 + 8 && y < h; y++)
                        for (int x = bx * 8; x < bx * 8 + 8 && x < w; x++, c++) {
                            const u8 *p = d + (u32)(h - 1 - y) * line + (u32)x * 3;
                            s[0] += p[2], s[1] += p[1], s[2] += p[0];
                        }
                    const u8 *r = blocks + (((size_t)k * bh + by) * bw + bx) * 3;
                    for (int i = 0; i < 3; i++) {
                        int e = abs((s[i] + c / 2) / c - r[i]);
                        if (e > worst)
                            worst = e;
                    }
                }
        }
        CHECK(worst <= BLOCK_TOL, "frames differ from FFmpeg's by %d", worst);
        /* out of order: every 7th, then backwards */
        int bad = 0;
        for (u32 i = 0; i < 2 * frames; i++) {
            u32 k = i < frames ? (i * 7) % frames : 2 * frames - 1 - i;
            if (!video_frame(f, k, dib, YUV_24) || memcmp(dib, all + (size_t)k * fsize, fsize))
                bad++;
        }
        CHECK(!bad, "%d frames differ when read out of order", bad);
        CHECK(!video_frame(f, frames, dib, YUV_24), "a frame past the end");
        CHECK(formats_agree(f, frames / 2, all + (size_t)(frames / 2) * fsize), "16, 24 and 32 bits differ");
        /* spoiled data: any picture, but no fault (the build has the sanitizers) */
        for (damage = 20; damage < 5000; damage *= 4)
            for (u32 k = 0; k < frames; k++)
                video_frame(f, (k * 7) % frames, dib, YUV_24);
        damage = 0;
        free(all);
        free(dib);
    }
    int pworst = 0;
    u32 got = 0;
    if (f->has_audio) {
        struct audio *a = &f->a;
        u32 per = (u32)a->samples;
        for (u32 k = 0; k < samples / per; k++) {
            CHECK(audio_frame(f, k), "audio frame %u", k);
            for (u32 i = 0; i < per * (u32)a->channels; i++, got++)
                if (got % 16 == 0) {
                    int r = (s16)(pcm_ref[got / 16 * 2] | pcm_ref[got / 16 * 2 + 1] << 8), e = abs(a->pcm[i] - r);
                    if (e > pworst)
                        pworst = e;
                }
        }
        CHECK(!audio_frame(f, samples / per) && a->all, "an audio frame past the end");
        CHECK(a->channels == ch && a->frames * per == samples, "audio %d ch, %u samples; want %d, %u", a->channels, a->frames * per, ch,
              samples);
        /* without a system stream it is an estimate, from the size of the file */
        CHECK(f->system ? a->length == samples : a->length >= samples && a->length < samples + samples / 8, "%u samples long, not %u",
              a->length, samples);
        CHECK(pworst <= (a->layer == 3 ? 1 : PCM_TOL), "sound differs from FFmpeg's by %d", pworst);
        /* a jump back decodes the frames before it first: the same samples */
        s16 keep[1152 * 2];
        for (u32 k = 1; k < a->frames; k += a->frames / 5) {
            audio_frame(f, k - 1);
            audio_frame(f, k);
            memcpy(keep, a->pcm, sizeof keep);
            audio_frame(f, 0);
            CHECK(audio_frame(f, k) && !memcmp(keep, a->pcm, 2 * per * (u32)a->channels), "audio frame %u after a jump", k);
        }
        /* spoiled data: any sound, but no fault */
        for (damage = 5; damage < 5000; damage *= 3) {
            a->win_n = 0;
            for (u32 k = 0; k < a->frames; k++) {
                a->win_n = 0;
                audio_frame(f, k);
            }
        }
        damage = 0;
    }
    printf("%s: %dx%d, %u frames, worst block %d; %d Hz x %d, %u samples, worst %d\n", name, f->v.w, f->v.h, f->v.nframes, worst,
           f->a.rate, f->a.channels, f->a.frames * (u32)f->a.samples, pworst);
    video_free(&f->v);
    free(f->a.at);
    free(f->ves.pc);
    free(f->aes.pc);
    fclose(f->h);
    free(f);
    free(ref);
}

/* The inverse DCT against one in floating point, on random blocks like
 * those of IEEE 1180: the largest error of a pixel, the mean square one and
 * the mean one, each over all pixels and over the worst place of the block. */
#include <math.h>
static void test_idct(int range)
{
    static double cs[8][8];
    const char *name = "IDCT";
    for (int k = 0; k < 8; k++)
        for (int n = 0; n < 8; n++)
            cs[k][n] = cos((2 * n + 1) * k * M_PI / 16) * (k ? 0.5 : sqrt(0.125));
    double sq[64] = { 0 }, sum[64] = { 0 }, sqs = 0, sums = 0, wsq = 0, wsum = 0;
    const int N = 10000;
    u32 seed = 1;
    int worst = 0;
    for (int t = 0; t < N; t++) {
        struct block b = { .rows = 0 };
        double in[8][8], out[8][8], tmp[8][8];
        /* a forward DCT of random pixels, rounded and clipped */
        for (int i = 0; i < 64; i++) {
            seed = seed * 1103515245u + 12345u;
            in[i / 8][i % 8] = (int)((seed >> 8) % (u32)(2 * range + 1)) - range;
        }
        for (int u = 0; u < 8; u++)
            for (int x = 0; x < 8; x++) {
                tmp[u][x] = 0;
                for (int y = 0; y < 8; y++)
                    tmp[u][x] += in[y][x] * cs[u][y];
            }
        for (int i = 0; i < 64; i++) {
            double v = 0;
            for (int x = 0; x < 8; x++)
                v += tmp[i / 8][x] * cs[i % 8][x];
            v = rint(v);
            /* half of the blocks have only their first rows or columns, as in videos */
            if ((t & 3) == 1 && i / 8 > 3)
                v = 0;
            if ((t & 3) == 2 && i % 8 > 3)
                v = 0;
            b.c[i] = (short)(v < -2048 ? -2048 : v > 2047 ? 2047 : v);
            if (b.c[i]) {
                b.rows |= 1u << (i / 8);
                b.right |= i & 4;
                b.last = 63;
            }
        }
        for (int v = 0; v < 8; v++)
            for (int x = 0; x < 8; x++) {
                tmp[v][x] = 0;
                for (int k = 0; k < 8; k++)
                    tmp[v][x] += b.c[v * 8 + k] * cs[k][x];
            }
        /* seen as pixels: 128 more, and those that are clipped do not count */
        u8 got[64] __attribute__((aligned(8)));
        memset(got, 128, sizeof got);
        block_add(&b, got, 8);
        MMX_END();
        for (int i = 0; i < 64; i++) {
            out[i / 8][i % 8] = 0;
            for (int k = 0; k < 8; k++)
                out[i / 8][i % 8] += tmp[k][i % 8] * cs[k][i / 8];
            double want = floor(out[i / 8][i % 8] + 0.5) + 128;
            CHECK(!b.c[i], "a coefficient left");
            if (want < 1 || want > 254)
                continue;
            int e = got[i] - (int)want;
            worst = imax(worst, abs(e));
            sq[i] += e * e;
            sum[i] += e;
        }
    }
    for (int i = 0; i < 64; i++) {
        sqs += sq[i] / N / 64;
        sums += sum[i] / N / 64;
        wsq = fmax(wsq, sq[i] / N);
        wsum = fmax(wsum, fabs(sum[i] / N));
    }
    printf("IDCT, pixels to %d: worst %d, mean square %.4f (%.4f), mean %.4f (%.4f)\n", range, worst, sqs, wsq, sums, wsum);
    CHECK(worst <= 1 && sqs <= 0.02 && wsq <= 0.06 && fabs(sums) <= 0.0015 && wsum <= 0.015, "worse than IEEE 1180 allows");
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "tests/video";
    test_idct(5);
    test_idct(120);
    test(dir, "MPEG1.MPG");
    test(dir, "STEREO.MPG");
    test(dir, "TONE.MP2");
    test(dir, "JOINT.MP3");
    test(dir, "LOW.MP3");
    test(dir, "MP3.WAV");
    /* not MPEG-1 */
    struct mfile *f = calloc(1, sizeof *f);
    char path[512];
    const char *name = "CVID.AVI";
    snprintf(path, sizeof path, "%s/%s", dir, name);
    f->h = fopen(path, "rb");
    if (f->h) {
        fseek(f->h, 0, SEEK_END);
        f->fsize = (u32)ftell(f->h);
        CHECK(!demux_open(f), "an AVI file taken for MPEG-1");
        fclose(f->h);
    }
    free(f);
    printf("mpgtest: %s\n", fails ? "FAIL" : "PASS");
    return fails != 0;
}
