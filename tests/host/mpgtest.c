/* MPGFILE's MPEG-1 decoders (w32/mpgfile) on the build machine, against
 * FFmpeg's decoding of the test files in tests/video as scripts/mkvideo.sh
 * cut it down into <name>.REF: the 8 x 8 block averages of every frame
 * and every 16th sample. Frames read out of order must equal the same
 * frames read in order.
 *   mpgtest <directory of the test files>
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../w32/mpgfile/mpg.h"

#define BLOCK_TOL 3                     /* the IDCT's rounding, averaged */
#define PCM_TOL 4                       /* the synthesis filter's */

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", name, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

int mfile_read(struct mfile *f, u32 off, void *buf, u32 n)
{
    return fseek(f->h, (long)off, SEEK_SET) == 0 && fread(buf, 1, n, f->h) == n;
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

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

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
            CHECK(video_frame(f, k, d), "frame %u", k);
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
            if (!video_frame(f, k, dib) || memcmp(dib, all + (size_t)k * fsize, fsize))
                bad++;
        }
        CHECK(!bad, "%d frames differ when read out of order", bad);
        CHECK(!video_frame(f, frames, dib), "a frame past the end");
        free(all);
        free(dib);
    }
    int pworst = 0;
    u32 got = 0;
    if (f->has_audio) {
        struct audio *a = &f->a;
        CHECK(a->channels == ch && a->frames * 1152 == samples, "audio %d ch, %u samples; want %d, %u", a->channels, a->frames * 1152,
              ch, samples);
        for (u32 k = 0; k < a->frames; k++) {
            CHECK(audio_frame(f, k), "audio frame %u", k);
            for (u32 i = 0; i < 1152 * (u32)a->channels; i++, got++)
                if (got % 16 == 0 && got / 16 < samples * (u32)ch / 16 + 1) {
                    int r = (s16)(pcm_ref[got / 16 * 2] | pcm_ref[got / 16 * 2 + 1] << 8), e = abs(a->pcm[i] - r);
                    if (e > pworst)
                        pworst = e;
                }
        }
        CHECK(pworst <= PCM_TOL, "sound differs from FFmpeg's by %d", pworst);
        /* a jump back decodes the frame before it first: the same samples */
        s16 keep[1152 * 2];
        u32 k = a->frames / 2;
        audio_frame(f, k);
        memcpy(keep, a->pcm, sizeof keep);
        audio_frame(f, 0);
        CHECK(audio_frame(f, k) && !memcmp(keep, a->pcm, 1152 * 2 * (u32)a->channels), "audio frame %u after a jump", k);
        CHECK(!audio_frame(f, a->frames), "an audio frame past the end");
    }
    printf("%s: %dx%d, %u frames, worst block %d; %d Hz x %d, %u samples, worst %d\n", name, f->v.w, f->v.h, f->v.nframes, worst,
           f->a.rate, f->a.channels, f->a.frames * 1152, pworst);
    video_free(&f->v);
    free(f->a.at);
    free(f->ves.pc);
    free(f->aes.pc);
    fclose(f->h);
    free(f);
    free(ref);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "tests/video";
    test(dir, "MPEG1.MPG");
    test(dir, "STEREO.MPG");
    test(dir, "TONE.MP2");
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
