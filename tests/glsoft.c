/* GLSOFT.EXE - OpenGL drawn in software (W98GL.DLL,
 * docs/cleanroom/opengl-software.md): what the parts of OpenGL 1.1 draw
 * and answer, read back from the buffers. Every part gets a context of its
 * own. The numbers are the specification's; a run on Windows 98 SE passes
 * too, but for what is marked.
 *
 * GLSOFT /T; the desktop may have any depth.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <GL/gl.h>
#define TEST "GLSOFT"
#define TEST_SCREEN
#define TEST_FAILS 1000
#include "lib/test.h"

#define W 64
#define H 48

static HWND win;
static HDC dc;
static int near_enough;                         /* how far a colour may be off */
static const char *part;

static DWORD at(int x, int y)
{
    BYTE p[4] = { 0, 0, 0, 0 };
    glReadPixels(x, y, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, p);
    return (DWORD)p[0] << 16 | (DWORD)p[1] << 8 | p[2];
}

static int like(DWORD a, DWORD b)
{
    for (int i = 0; i < 24; i += 8) {
        int d = (int)(a >> i & 255) - (int)(b >> i & 255);
        if (d > near_enough || d < -near_enough)
            return 0;
    }
    return 1;
}
#define PIXEL(x, y, want)                                                                       \
    do {                                                                                        \
        DWORD c_ = at(x, y);                                                                    \
        CHECK(like(c_, want), "%s: %d, %d is %lx, want %lx", part, x, y, c_, (DWORD)(want));    \
    } while (0)
#define ERROR_IS(want)                                                                          \
    do {                                                                                        \
        GLenum e_ = glGetError();                                                               \
        CHECK(e_ == (want), "%s: glGetError %x, want %x", part, e_, want);                      \
    } while (0)

static void box(float l, float b, float r, float t, float z)
{
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex3f(l, b, z);
    glTexCoord2f(1, 0); glVertex3f(r, b, z);
    glTexCoord2f(1, 1); glVertex3f(r, t, z);
    glTexCoord2f(0, 1); glVertex3f(l, t, z);
    glEnd();
}
static void color(DWORD c) { glColor3ub((BYTE)(c >> 16), (BYTE)(c >> 8), (BYTE)c); }

/* ------------------------------------------------------------ the parts */

static void t_depth(void)
{
    glEnable(GL_DEPTH_TEST);
    color(0xFF0000);
    box(0, 0, 40, 40, 0);
    color(0x00FF00);
    box(20, 20, 60, 44, -0.5f);                 /* z = 0.75: behind */
    PIXEL(30, 30, 0xFF0000);
    PIXEL(50, 30, 0x00FF00);
    color(0x0000FF);
    glDepthFunc(GL_GREATER);
    box(0, 0, W, H, -0.25f);
    PIXEL(30, 30, 0x0000FF);
    PIXEL(50, 30, 0x00FF00);
    float z = 0;
    glReadPixels(50, 30, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
    CHECK(z > 0.749f && z < 0.751f, "%s: a depth of %d / 1000", part, (int)(z * 1000));
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_ALWAYS);
    box(0, 0, W, H, 1);
    glReadPixels(50, 30, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
    CHECK(z > 0.749f && z < 0.751f, "%s: glDepthMask", part);
    glDepthMask(GL_TRUE);
    glDepthRange(0, 0.5);
    box(0, 0, W, H, 0);
    glReadPixels(5, 5, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
    CHECK(z > 0.249f && z < 0.251f, "%s: glDepthRange: %d / 1000", part, (int)(z * 1000));
    glClearDepth(0.125);
    glClear(GL_DEPTH_BUFFER_BIT);
    glReadPixels(5, 5, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
    CHECK(z > 0.124f && z < 0.126f, "%s: glClearDepth: %d / 1000", part, (int)(z * 1000));
}

static void t_stencil(void)
{
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_ALWAYS, 3, ~0u);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    color(0xFF0000);
    box(8, 8, 24, 24, 0);
    glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
    box(16, 8, 24, 24, 0);
    BYTE s[2] = { 9, 9 };
    glReadPixels(15, 10, 2, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, s);
    CHECK(s[0] == 3 && s[1] == 4, "%s: values %d %d", part, s[0], s[1]);
    glStencilFunc(GL_EQUAL, 4, ~0u);
    glStencilOp(GL_ZERO, GL_KEEP, GL_KEEP);
    color(0x0000FF);
    box(0, 0, W, H, 0);
    PIXEL(12, 12, 0xFF0000);
    PIXEL(20, 12, 0x0000FF);
    PIXEL(40, 12, 0);
    glReadPixels(15, 10, 2, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, s);
    CHECK(s[0] == 0 && s[1] == 4, "%s: after a failed test %d %d", part, s[0], s[1]);
    glEnable(GL_DEPTH_TEST);
    glStencilFunc(GL_ALWAYS, 0, ~0u);
    glStencilOp(GL_KEEP, GL_INVERT, GL_KEEP);
    box(0, 0, W, H, 0);
    box(0, 0, 8, H, -1);
    glReadPixels(7, 40, 2, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, s);
    CHECK(s[0] == 255 && s[1] == 0, "%s: a failed depth test %d %d", part, s[0], s[1]);
    glStencilMask(0x0F);
    glClearStencil(0xAA);
    glClear(GL_STENCIL_BUFFER_BIT);
    glReadPixels(7, 40, 2, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, s);
    CHECK(s[0] == 0xFA && s[1] == 0x0A, "%s: glClear with a mask %x %x", part, s[0], s[1]);
}

static void t_blend(void)
{
    /* 255 0 128 with an alpha of 128 on 0 128 64 */
    static const struct { GLenum s, d; DWORD want; } t[] = {
        { GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, 0x804060 }, { GL_ONE, GL_ONE, 0xFF80C0 }, { GL_ZERO, GL_SRC_COLOR, 0x000020 },
        { GL_DST_COLOR, GL_ZERO, 0x000020 }, { GL_ONE_MINUS_DST_COLOR, GL_ONE, 0xFF80A0 }, { GL_ONE, GL_ZERO, 0xFF0080 },
        { GL_ZERO, GL_ONE, 0x008040 }, { GL_ZERO, GL_ONE_MINUS_SRC_COLOR, 0x008020 }, { GL_DST_ALPHA, GL_ZERO, 0xFF0080 },
        { GL_SRC_ALPHA_SATURATE, GL_ONE, 0x008040 },
    };
    for (int i = 0; i < (int)(sizeof t / sizeof *t); i++) {
        glDisable(GL_BLEND);
        color(0x008040);
        box(0, 0, W, H, 0);
        glEnable(GL_BLEND);
        glBlendFunc(t[i].s, t[i].d);
        glColor4ub(255, 0, 128, 128);
        box(0, 0, W, H, 0);
        DWORD c = at(20, 20);
        near_enough += 3;
        CHECK(like(c, t[i].want), "%s: factors %x %x: %lx, want %lx", part, t[i].s, t[i].d, c, t[i].want);
        near_enough -= 3;
    }
    glDisable(GL_BLEND);
    color(0xFFFF00);
    box(0, 0, W, H, 0);
    glEnable(GL_COLOR_LOGIC_OP);
    glLogicOp(GL_XOR);
    color(0xFF00FF);
    box(0, 0, 32, H, 0);
    PIXEL(10, 10, 0x00FFFF);
    PIXEL(40, 10, 0xFFFF00);
    glLogicOp(GL_INVERT);
    box(32, 0, W, H, 0);
    PIXEL(40, 10, 0x0000FF);
}

static void t_masks(void)
{
    color(0xFFFFFF);
    glColorMask(1, 0, 1, 1);
    box(0, 0, W, H, 0);
    PIXEL(10, 10, 0xFF00FF);
    glClearColor(0, 1, 0, 0);
    glColorMask(0, 1, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    PIXEL(10, 10, 0xFFFFFF);
    glColorMask(1, 1, 1, 1);
    glEnable(GL_SCISSOR_TEST);
    glScissor(4, 6, 10, 12);
    glClear(GL_COLOR_BUFFER_BIT);
    PIXEL(4, 6, 0x00FF00);
    PIXEL(13, 17, 0x00FF00);
    PIXEL(14, 17, 0xFFFFFF);
    PIXEL(13, 18, 0xFFFFFF);
    PIXEL(3, 6, 0xFFFFFF);
    color(0xFF0000);
    box(0, 0, W, H, 0);
    PIXEL(4, 6, 0xFF0000);
    PIXEL(20, 6, 0xFFFFFF);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GEQUAL, 0.5f);
    glColor4f(0, 0, 1, 0.25f);
    box(0, 0, W, H, 0);
    PIXEL(4, 6, 0xFF0000);
    glColor4f(0, 0, 1, 0.75f);
    box(0, 0, W, H, 0);
    PIXEL(4, 6, 0x0000FF);
}

static const BYTE four[] = { 255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 64, 255, 255, 255, 0 };

static void t_texture(void)
{
    GLuint n[2];
    glGenTextures(2, n);
    CHECK(n[0] && n[1] && n[0] != n[1] && !glIsTexture(n[0]), "%s: names", part);
    glBindTexture(GL_TEXTURE_2D, n[0]);
    CHECK(glIsTexture(n[0]), "%s: glIsTexture", part);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, four);
    glEnable(GL_TEXTURE_2D);
    color(0xFFFFFF);
    box(0, 0, 32, 32, 0);
    PIXEL(8, 8, 0xFFFFFF);                      /* the filter wants mipmaps that are not there: no texture */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    box(0, 0, 32, 32, 0);
    PIXEL(8, 8, 0xFF0000);
    PIXEL(24, 8, 0x00FF00);
    PIXEL(8, 24, 0x0000FF);
    PIXEL(24, 24, 0xFFFFFF);
    /* the environment */
    color(0x808080);
    box(0, 0, 32, 32, 0);
    PIXEL(8, 8, 0x800000);
    PIXEL(24, 24, 0x808080);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    box(0, 0, 32, 32, 0);
    PIXEL(24, 24, 0xFFFFFF);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
    color(0x000000);
    box(0, 0, 32, 32, 0);
    PIXEL(24, 24, 0x000000);
    PIXEL(24, 8, 0x008000);
    PIXEL(8, 8, 0xFF0000);
    static const GLfloat red[] = { 1, 0, 0, 0 };
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, red);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_BLEND);
    color(0x00FF00);
    box(0, 0, 32, 32, 0);
    PIXEL(24, 24, 0xFF0000);
    PIXEL(24, 8, 0x000000);
    PIXEL(8, 24, 0x00FF00);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    color(0xFFFFFF);
    /* a part of it, repeat and clamp */
    static const BYTE yellow[] = { 255, 255, 0 };
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 1, 1, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, yellow);
    glBegin(GL_QUADS);
    glTexCoord2f(-1, 0); glVertex2f(0, 0);
    glTexCoord2f(1, 0); glVertex2f(64, 0);
    glTexCoord2f(1, 1); glVertex2f(64, 32);
    glTexCoord2f(-1, 1); glVertex2f(0, 32);
    glEnd();
    PIXEL(8, 8, 0xFF0000);
    PIXEL(24, 24, 0xFFFF00);
    PIXEL(56, 24, 0xFFFF00);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glBegin(GL_QUADS);
    glTexCoord2f(-1, 0); glVertex2f(0, 0);
    glTexCoord2f(1, 0); glVertex2f(64, 0);
    glTexCoord2f(1, 1); glVertex2f(64, 32);
    glTexCoord2f(-1, 1); glVertex2f(0, 32);
    glEnd();
    PIXEL(24, 8, 0xFF0000);
    PIXEL(24, 24, 0x0000FF);
    /* back again */
    BYTE got[16];
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, got);
    CHECK(got[0] == 255 && got[1] == 0 && got[7] == 128 && got[12] == 255 && got[14] == 0 && got[15] == 255, "%s: glGetTexImage %x %x %x %x", part,
          got[0], got[7], got[14], got[15]);
    GLint v = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &v);
    CHECK(v == 2, "%s: the width %d", part, v);
    glTexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGB, 4096, 4096, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
    glGetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &v);
    CHECK(!v, "%s: a proxy that is too large", part);
    glTexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGB, 64, 32, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
    glGetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &v);
    CHECK(v == 32, "%s: a proxy: %d", part, v);
    ERROR_IS(GL_NO_ERROR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 3, 4, 0, GL_RGB, GL_UNSIGNED_BYTE, four);
    ERROR_IS(GL_INVALID_VALUE);
    /* mipmaps: each level has its colour */
    glBindTexture(GL_TEXTURE_2D, n[1]);
    for (int l = 0; l < 4; l++) {
        BYTE p[8 * 8 * 3];
        for (int i = 0; i < 64; i++) {
            p[i * 3] = l & 1 ? 255 : 0;
            p[i * 3 + 1] = l & 2 ? 255 : 0;
            p[i * 3 + 2] = l ? 0 : 255;
        }
        glTexImage2D(GL_TEXTURE_2D, l, GL_RGB, 8 >> l, 8 >> l, 0, GL_RGB, GL_UNSIGNED_BYTE, p);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    box(0, 0, 8, 8, 0);
    PIXEL(4, 4, 0x0000FF);
    box(0, 0, 4, 4, 0);
    PIXEL(2, 2, 0xFF0000);
    box(0, 0, 2, 2, 0);
    PIXEL(1, 1, 0x00FF00);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_LINEAR);
    glMatrixMode(GL_TEXTURE);
    glScalef(1.41421f, 1.41421f, 1);            /* a level of detail of 1.5 */
    glMatrixMode(GL_MODELVIEW);
    box(0, 0, 4, 4, 0);
    near_enough += 4;
    PIXEL(2, 2, 0x808000);
    near_enough -= 4;
    /* from the screen */
    glDisable(GL_TEXTURE_2D);
    color(0x00FFFF);
    box(0, 0, 16, 16, 0);
    glEnable(GL_TEXTURE_2D);
    glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 0, 0, 8, 8, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    color(0xFFFFFF);
    box(32, 32, 48, 48, 0);
    PIXEL(40, 40, 0x00FFFF);
    glDeleteTextures(2, n);
    CHECK(!glIsTexture(n[1]), "%s: glDeleteTextures", part);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &v);
    CHECK(!v, "%s: a deleted texture is bound no more", part);
    ERROR_IS(GL_NO_ERROR);
}

static void t_formats(void)
{
    static const WORD shorts[] = { 0xFFFF, 0, 0x8000 };
    static const GLfloat floats[] = { 0, 1, 0.5f };
    static const BYTE lum[] = { 0x80, 0xFF, 0, 0, 0xFF, 0xFF, 0, 0 };
    static const BYTE bgr[] = { 0xFF, 0x80, 0, 0 };
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glRasterPos2i(3, 5);
    glDrawPixels(1, 1, GL_RGB, GL_UNSIGNED_SHORT, shorts);
    PIXEL(3, 5, 0xFF0080);
    glDrawPixels(1, 1, GL_RGB, GL_FLOAT, floats);
    PIXEL(3, 5, 0x00FF80);
    glDrawPixels(2, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE, lum);
    PIXEL(3, 5, 0x808080);
    PIXEL(4, 5, 0xFFFFFF);
    glDrawPixels(1, 1, 0x80E0, GL_UNSIGNED_BYTE, bgr);
    PIXEL(3, 5, 0x0080FF);
    glDrawPixels(1, 1, GL_GREEN, GL_UNSIGNED_BYTE, lum);
    PIXEL(3, 5, 0x008000);
    glPixelZoom(4, 3);
    glDrawPixels(1, 1, GL_RGB, GL_UNSIGNED_BYTE, four);
    PIXEL(3, 5, 0xFF0000);
    PIXEL(6, 7, 0xFF0000);
    PIXEL(7, 7, 0);
    PIXEL(6, 8, 0);
    glPixelZoom(1, 1);
    /* scale, bias and the store's rows */
    glPixelTransferf(GL_RED_SCALE, 0.5f);
    glPixelTransferf(GL_BLUE_BIAS, 1);
    glDrawPixels(1, 1, GL_RGB, GL_UNSIGNED_BYTE, four);
    glPixelTransferf(GL_RED_SCALE, 1);
    glPixelTransferf(GL_BLUE_BIAS, 0);
    PIXEL(3, 5, 0x8000FF);
    static const BYTE rows[] = { 1, 1, 1, 1, 1, 1, 1, 1, 0, 255, 0, 1, 1, 1, 1, 1 };
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 2);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 1);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glDrawPixels(1, 1, GL_RGB, GL_UNSIGNED_BYTE, rows);
    PIXEL(3, 5, 0x00FF00);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    /* bitmaps: the colour is that of glRasterPos, the position moves */
    color(0xFF0000);
    glRasterPos2i(10, 10);
    color(0x00FF00);
    static const BYTE bits[] = { 0xA0, 0x40 };
    glBitmap(3, 2, 0, 0, 5, 1, bits);
    PIXEL(10, 10, 0xFF0000);
    PIXEL(11, 10, 0);
    PIXEL(12, 10, 0xFF0000);
    PIXEL(11, 11, 0xFF0000);
    GLfloat p[4];
    glGetFloatv(GL_CURRENT_RASTER_POSITION, p);
    CHECK((int)(p[0] + 0.1f) == 15 && (int)(p[1] + 0.1f) == 11, "%s: the raster position %d, %d", part, (int)p[0], (int)p[1]);
    glRasterPos2i(100, 100);
    GLboolean ok = 1;
    glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &ok);
    CHECK(!ok, "%s: a raster position outside", part);
    /* reading and copying */
    glRasterPos2i(30, 30);
    glCopyPixels(10, 10, 3, 2, GL_COLOR);
    PIXEL(30, 30, 0xFF0000);
    PIXEL(31, 30, 0);
    PIXEL(31, 31, 0xFF0000);
    BYTE got[32];
    memset(got, 7, sizeof got);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(30, 30, 3, 2, GL_RGB, GL_UNSIGNED_BYTE, got);
    CHECK(got[0] > 200 && got[3] < 50 && got[6] > 200 && got[9] == 7 && got[12] < 50 && got[15] > 200, "%s: glReadPixels in rows of 12 bytes", part);
    glReadPixels(30, 30, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, got);
    CHECK(got[3] == 255, "%s: alpha is %d", part, got[3]);
    GLfloat z = 0.25f;
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDrawPixels(1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
    z = 0;
    glReadPixels(30, 30, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
    CHECK(z > 0.249f && z < 0.251f, "%s: a depth drawn: %d / 1000", part, (int)(z * 1000));
    ERROR_IS(GL_NO_ERROR);
    glDrawPixels(1, 1, GL_RGB, GL_BITMAP, got);
    ERROR_IS(GL_INVALID_ENUM);
}

static void t_light(void)
{
    static const GLfloat dir[] = { 0, 0, 1, 0 }, grey[] = { 0.5f, 0.5f, 0.5f, 1 }, red[] = { 1, 0, 0, 1 }, black[] = { 0, 0, 0, 1 }, white[] = { 1, 1, 1, 1 };
    glEnable(GL_LIGHTING);
    glNormal3f(0, 0, 1);
    box(0, 0, W, H, 0);
    PIXEL(5, 5, 0x0A0A0A);                      /* 0.2 * 0.2 of the ambient light */
    glEnable(GL_LIGHT0);
    glLightfv(GL_LIGHT0, GL_POSITION, dir);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, black);
    glMaterialfv(GL_FRONT, GL_DIFFUSE, red);
    box(0, 0, W, H, 0);
    PIXEL(5, 5, 0xFF0000);
    glNormal3f(0, 0.8660254f, 0.5f);
    box(0, 0, W, H, 0);
    PIXEL(5, 5, 0x800000);
    glNormal3f(0, 0, -1);
    glMaterialfv(GL_FRONT, GL_EMISSION, grey);
    box(0, 0, W, H, 0);
    PIXEL(5, 5, 0x808080);
    glMaterialfv(GL_FRONT, GL_EMISSION, black);
    /* the back with its own material */
    glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, 1);
    glMaterialfv(GL_BACK, GL_DIFFUSE, white);
    glFrontFace(GL_CW);
    box(0, 0, W, H, 0);
    PIXEL(5, 5, 0xFFFFFF);
    glFrontFace(GL_CCW);
    glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
    /* a spot and distance */
    static const GLfloat place[] = { 32, 24, 1, 1 }, down[] = { 0, 0, -1 };
    glNormal3f(0, 0, 1);
    glLightfv(GL_LIGHT0, GL_POSITION, place);
    glLightfv(GL_LIGHT0, GL_SPOT_DIRECTION, down);
    glLightf(GL_LIGHT0, GL_SPOT_CUTOFF, 45);
    glBegin(GL_POINTS);
    glVertex2f(32.5f, 24.5f);
    glVertex2f(40.5f, 24.5f);
    glEnd();
    CHECK(at(32, 24) >> 16 > 150, "%s: under the spot %lx", part, at(32, 24));
    PIXEL(40, 24, 0);
    /* the colour as a material, specular light */
    glLightf(GL_LIGHT0, GL_SPOT_CUTOFF, 180);
    glLightfv(GL_LIGHT0, GL_POSITION, dir);
    glEnable(GL_COLOR_MATERIAL);
    color(0x00FF00);
    box(0, 0, W, H, 0);
    PIXEL(5, 5, 0x00FF00);
    glMaterialfv(GL_FRONT, GL_SPECULAR, red);
    glMaterialf(GL_FRONT, GL_SHININESS, 20);
    box(0, 0, W, H, 0);
    PIXEL(5, 5, 0xFFFF00);
    glNormal3f(0, 0, 2);
    glEnable(GL_NORMALIZE);
    glMaterialfv(GL_FRONT, GL_SPECULAR, black);
    color(0x008000);
    box(0, 0, W, H, 0);
    PIXEL(5, 5, 0x008000);
    glMaterialf(GL_FRONT, GL_SHININESS, 200);
    ERROR_IS(GL_INVALID_VALUE);
}

static void t_fog(void)
{
    static const GLfloat blue[] = { 0, 0, 1, 1 };
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, W, 0, H, 0, 10);
    glMatrixMode(GL_MODELVIEW);
    glEnable(GL_FOG);
    glFogfv(GL_FOG_COLOR, blue);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, 2);
    glFogf(GL_FOG_END, 6);
    color(0xFF0000);
    box(0, 0, 16, H, -1);
    box(16, 0, 32, H, -4);
    box(32, 0, 48, H, -8);
    PIXEL(8, 8, 0xFF0000);
    PIXEL(24, 8, 0x800080);
    PIXEL(40, 8, 0x0000FF);
    glFogi(GL_FOG_MODE, GL_EXP);
    glFogf(GL_FOG_DENSITY, 0.693147f / 4);
    box(16, 0, 32, H, -4);
    PIXEL(24, 8, 0x800080);
    glFogi(GL_FOG_MODE, GL_EXP2);
    glFogf(GL_FOG_DENSITY, 0.8325546f / 4);
    box(16, 0, 32, H, -4);
    PIXEL(24, 8, 0x800080);
}

static void t_primitives(void)
{
    color(0xFFFFFF);
    glBegin(GL_TRIANGLE_STRIP);
    glVertex2f(0, 0); glVertex2f(0, 16); glVertex2f(16, 0); glVertex2f(16, 16); glVertex2f(32, 0);
    glEnd();
    PIXEL(2, 2, 0xFFFFFF);
    PIXEL(14, 14, 0xFFFFFF);
    PIXEL(18, 4, 0xFFFFFF);
    PIXEL(30, 14, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(16, 16); glVertex2f(0, 0); glVertex2f(32, 0); glVertex2f(32, 32); glVertex2f(0, 32);
    glEnd();
    PIXEL(16, 4, 0xFFFFFF);
    PIXEL(28, 16, 0xFFFFFF);
    PIXEL(16, 28, 0xFFFFFF);
    PIXEL(4, 16, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glBegin(GL_QUAD_STRIP);
    glVertex2f(0, 0); glVertex2f(0, 8); glVertex2f(8, 0); glVertex2f(8, 8); glVertex2f(16, 0); glVertex2f(16, 8);
    glEnd();
    PIXEL(4, 4, 0xFFFFFF);
    PIXEL(15, 7, 0xFFFFFF);
    PIXEL(17, 4, 0);
    glBegin(GL_LINE_LOOP);
    glVertex2f(20.5f, 20.5f); glVertex2f(30.5f, 20.5f); glVertex2f(30.5f, 30.5f); glVertex2f(20.5f, 30.5f);
    glEnd();
    PIXEL(25, 20, 0xFFFFFF);
    PIXEL(30, 25, 0xFFFFFF);
    PIXEL(25, 30, 0xFFFFFF);
    PIXEL(20, 25, 0xFFFFFF);
    PIXEL(25, 25, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    /* flat: the last vertex' colour, of a polygon the first's */
    glShadeModel(GL_FLAT);
    glBegin(GL_TRIANGLES);
    color(0xFF0000); glVertex2f(0, 0);
    color(0x00FF00); glVertex2f(16, 0);
    color(0x0000FF); glVertex2f(0, 16);
    glEnd();
    PIXEL(4, 4, 0x0000FF);
    glBegin(GL_POLYGON);
    color(0xFF0000); glVertex2f(0, 0);
    color(0x00FF00); glVertex2f(16, 0);
    color(0x0000FF); glVertex2f(16, 16);
    color(0xFFFFFF); glVertex2f(0, 16);
    glEnd();
    PIXEL(4, 4, 0xFF0000);
    /* culling and modes */
    glEnable(GL_CULL_FACE);
    color(0x00FF00);
    glFrontFace(GL_CW);
    box(0, 0, 16, 16, 0);
    PIXEL(4, 4, 0xFF0000);
    glCullFace(GL_FRONT);
    box(0, 0, 16, 16, 0);
    PIXEL(4, 4, 0x00FF00);
    glDisable(GL_CULL_FACE);
    glClear(GL_COLOR_BUFFER_BIT);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    box(4.5f, 4.5f, 20.5f, 20.5f, 0);
    PIXEL(10, 4, 0x00FF00);
    PIXEL(4, 10, 0x00FF00);
    PIXEL(10, 10, 0);
    glPolygonMode(GL_FRONT_AND_BACK, GL_POINT);
    glClear(GL_COLOR_BUFFER_BIT);
    box(4.5f, 4.5f, 20.5f, 20.5f, 0);
    PIXEL(4, 4, 0x00FF00);
    PIXEL(10, 4, 0);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    /* clipping: by the volume and by a plane */
    glClear(GL_COLOR_BUFFER_BIT);
    glBegin(GL_TRIANGLES);
    glVertex2f(-1000, -1000); glVertex2f(1000, -1000); glVertex2f(0, 1000);
    glEnd();
    PIXEL(0, 0, 0x00FF00);
    PIXEL(63, 47, 0x00FF00);
    static const GLdouble plane[] = { 1, 0, 0, -32 };
    glClipPlane(GL_CLIP_PLANE0, plane);
    glEnable(GL_CLIP_PLANE0);
    color(0xFF0000);
    box(0, 0, W, H, 0);
    PIXEL(31, 10, 0x00FF00);
    PIXEL(33, 10, 0xFF0000);
    glDisable(GL_CLIP_PLANE0);
    color(0x0000FF);
    box(0, 0, W, H, 5);                         /* beyond the near plane */
    PIXEL(33, 10, 0xFF0000);
    /* perspective across the eye */
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-1, 1, -1, 1, 1, 100);
    glMatrixMode(GL_MODELVIEW);
    glBegin(GL_QUADS);
    glVertex3f(-50, -1, 50); glVertex3f(50, -1, 50); glVertex3f(50, -1, -90); glVertex3f(-50, -1, -90);
    glEnd();
    PIXEL(32, 2, 0x0000FF);
    PIXEL(32, 40, 0xFF0000);
    ERROR_IS(GL_NO_ERROR);
    glBegin(77);
    ERROR_IS(GL_INVALID_ENUM);
    glEnd();
    ERROR_IS(GL_INVALID_OPERATION);
    glBegin(GL_POINTS);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnd();
    ERROR_IS(GL_INVALID_OPERATION);
}

static void t_offset(void)
{
    glEnable(GL_DEPTH_TEST);
    color(0xFF0000);
    box(0, 0, W, H, 0);
    color(0x00FF00);
    box(0, 0, 32, H, 0);                        /* GL_LESS: not drawn */
    PIXEL(8, 8, 0xFF0000);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(0, -1);
    box(0, 0, 32, H, 0);
    PIXEL(8, 8, 0x00FF00);
}

static void t_lists(void)
{
    GLuint l = glGenLists(3);
    CHECK(l && glIsList(l) && glIsList(l + 2), "%s: glGenLists %u", part, l);
    glNewList(l, GL_COMPILE);
    color(0xFF0000);
    box(0, 0, 16, 16, 0);
    glEndList();
    PIXEL(4, 4, 0);
    glCallList(l);
    PIXEL(4, 4, 0xFF0000);
    glNewList(l + 1, GL_COMPILE_AND_EXECUTE);
    glPushMatrix();
    glTranslatef(16, 0, 0);
    glCallList(l);
    glPopMatrix();
    glEndList();
    PIXEL(20, 4, 0xFF0000);
    /* data that the program has changed since */
    GLfloat m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 32, 0, 1 };
    BYTE tex[4] = { 0, 255, 0, 255 };
    glNewList(l + 2, GL_COMPILE);
    glPushMatrix();
    glMultMatrixf(m);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glEnable(GL_TEXTURE_2D);
    color(0xFFFFFF);
    box(0, 0, 8, 8, 0);
    glDisable(GL_TEXTURE_2D);
    glPopMatrix();
    glEndList();
    m[13] = 0;
    tex[1] = 0;
    glCallList(l + 2);
    PIXEL(4, 34, 0x00FF00);
    PIXEL(4, 4, 0xFF0000);
    /* glCallLists with a base, and one list made again */
    glNewList(l, GL_COMPILE);
    color(0x0000FF);
    box(48, 0, 64, 16, 0);
    glEndList();
    static const BYTE names[] = { 0, 200 };
    glListBase(l);
    glCallLists(2, GL_UNSIGNED_BYTE, names);
    PIXEL(50, 4, 0x0000FF);
    /* arrays are read when the list is made */
    GLfloat v[] = { 32, 32, 48, 32, 48, 48, 32, 48 };
    glVertexPointer(2, GL_FLOAT, 0, v);
    glEnableClientState(GL_VERTEX_ARRAY);
    glNewList(l, GL_COMPILE);
    glDrawArrays(GL_QUADS, 0, 4);
    glEndList();
    memset(v, 0, sizeof v);
    color(0xFFFF00);
    glCallList(l);
    PIXEL(40, 40, 0xFFFF00);
    glNewList(l, 77);
    ERROR_IS(GL_INVALID_ENUM);
    glEndList();
    ERROR_IS(GL_INVALID_OPERATION);
    glDeleteLists(l, 3);
    CHECK(!glIsList(l) && !glIsList(l + 2), "%s: glDeleteLists", part);
    glCallList(l);
    ERROR_IS(GL_NO_ERROR);
}

static void t_arrays(void)
{
    static const short v[] = { 0, 0, 16, 0, 16, 16, 0, 16, 32, 0, 32, 16 };
    static const BYTE c[] = { 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0 };
    static const WORD i[] = { 1, 4, 5, 2 };
    static const GLfloat mix[] = { 0, 1, 1, 0, 32, 0,   0, 1, 1, 16, 32, 0,   0, 1, 1, 16, 48, 0 };
    glShadeModel(GL_FLAT);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(2, GL_SHORT, 0, v);
    glColorPointer(3, GL_UNSIGNED_BYTE, 0, c);
    glDrawArrays(GL_QUADS, 0, 4);
    PIXEL(4, 4, 0xFFFFFF);
    glDrawElements(GL_QUADS, 4, GL_UNSIGNED_SHORT, i);
    PIXEL(20, 4, 0x0000FF);
    glBegin(GL_TRIANGLES);
    glArrayElement(0); glArrayElement(1); glArrayElement(2);
    glEnd();
    PIXEL(12, 4, 0x0000FF);
    glInterleavedArrays(GL_C3F_V3F, 0, mix);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    PIXEL(14, 36, 0x00FFFF);
    GLvoid *p = NULL;
    glGetPointerv(GL_COLOR_ARRAY_POINTER, &p);
    CHECK(p == mix, "%s: glGetPointerv", part);
    ERROR_IS(GL_NO_ERROR);
}

static void t_eval(void)
{
    static const GLfloat line[] = { 0, 8.5f, 0, 32, 8.5f, 0 }, flat[] = { 0, 16, 0, 32, 16, 0, 0, 48, 0, 32, 48, 0 };
    glMap1f(GL_MAP1_VERTEX_3, 0, 1, 3, 2, line);
    glEnable(GL_MAP1_VERTEX_3);
    glMapGrid1f(4, 0, 1);
    color(0xFF0000);
    glEvalMesh1(GL_LINE, 0, 4);
    PIXEL(2, 8, 0xFF0000);
    PIXEL(30, 8, 0xFF0000);
    PIXEL(34, 8, 0);
    glMap2f(GL_MAP2_VERTEX_3, 0, 1, 3, 2, 0, 1, 6, 2, flat);
    glEnable(GL_MAP2_VERTEX_3);
    glMapGrid2f(2, 0, 1, 2, 0, 1);
    glEvalMesh2(GL_FILL, 0, 2, 0, 2);
    PIXEL(4, 20, 0xFF0000);
    PIXEL(28, 44, 0xFF0000);
    PIXEL(40, 30, 0);
    GLint n = 0;
    glGetMapiv(GL_MAP1_VERTEX_3, GL_ORDER, &n);
    CHECK(n == 2, "%s: an order of %d", part, n);
}

static void t_feedback(void)
{
    static GLfloat f[64];
    glFeedbackBuffer(64, GL_2D, f);
    glRenderMode(GL_FEEDBACK);
    glPassThrough(9);
    box(4, 6, 10, 12, 0);
    glBegin(GL_POINTS); glVertex2f(20, 21); glVertex2f(-20, 21); glEnd();
    int n = glRenderMode(GL_RENDER);
    /* SE hands a quadrilateral out as two triangles, 1 2 3 and 3 4 1 */
    static const int want[] = { GL_PASS_THROUGH_TOKEN, 9, GL_POLYGON_TOKEN, 3, 4, 6, 10, 6, 10, 12, GL_POLYGON_TOKEN, 3, 10, 12, 4, 12, 4, 6,
                                GL_POINT_TOKEN, 20, 21 };
    int same = 0;
    while (same < 21 && (int)(f[same] + 0.1f) == want[same])
        same++;
    CHECK(n == 21 && same == 21,
          "%s: %d values, %x %d %x %d %d %d", part, n, (int)f[0], (int)f[1], (int)f[2], (int)f[3], (int)f[4], (int)f[5]);
    PIXEL(6, 8, 0);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glRenderMode(GL_FEEDBACK);
    box(4, 6, 10, 12, 0);
    n = glRenderMode(GL_RENDER);
    CHECK(n == 20 && f[0] == (GLfloat)GL_LINE_RESET_TOKEN && f[5] == (GLfloat)GL_LINE_TOKEN, "%s: a polygon's edges: %d values", part, n);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    static GLuint s[64];
    glSelectBuffer(64, s);
    glRenderMode(GL_SELECT);
    glInitNames();
    glPushName(1);
    box(4, 6, 10, 12, 0);
    glLoadName(2);
    box(-20, -20, -10, -10, 0);
    glLoadName(3);
    glPushName(4);
    box(4, 6, 10, 12, -0.5f);
    n = glRenderMode(GL_RENDER);
    CHECK(n == 2 && s[0] == 1 && s[3] == 1 && s[4] == 2 && s[7] == 3 && s[8] == 4 && s[1] == s[2] && s[5] > s[1],
          "%s: %d hits, %u %u %u %u %u", part, n, s[0], s[3], s[4], s[7], s[8]);
}

static void t_accum(void)
{
    color(0xFF8000);
    box(0, 0, W, H, 0);
    glAccum(GL_LOAD, 0.5f);
    glClear(GL_COLOR_BUFFER_BIT);
    color(0x0000FF);
    box(0, 0, 32, H, 0);
    glAccum(GL_ACCUM, 0.5f);
    glAccum(GL_RETURN, 1);
    near_enough += 4;
    PIXEL(8, 8, 0x804080);
    PIXEL(40, 8, 0x804000);
    near_enough -= 4;
}

static void t_state(void)
{
    GLfloat f[16];
    GLint i[4];
    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT);
    glEnable(GL_BLEND);
    glColor3f(0.25f, 0.5f, 0.75f);
    glLineWidth(3);
    glPopAttrib();
    glGetFloatv(GL_CURRENT_COLOR, f);
    CHECK(!glIsEnabled(GL_BLEND) && f[0] == 1 && f[1] == 1, "%s: glPopAttrib", part);
    glGetFloatv(GL_LINE_WIDTH, f);
    CHECK(f[0] == 3, "%s: what glPushAttrib did not name stays", part);
    glPopAttrib();
    ERROR_IS(GL_STACK_UNDERFLOW);
    glLoadIdentity();
    glTranslatef(1, 2, 3);
    glRotatef(90, 0, 0, 1);
    glScalef(2, 3, 4);
    glGetFloatv(GL_MODELVIEW_MATRIX, f);
    CHECK(f[0] > -1e-5f && f[0] < 1e-5f && f[1] == 2 && f[4] == -3 && f[10] == 4 && f[12] == 1 && f[14] == 3, "%s: matrices", part);
    for (int k = 0; k < 31; k++)
        glPushMatrix();
    ERROR_IS(GL_NO_ERROR);
    glPushMatrix();
    ERROR_IS(GL_STACK_OVERFLOW);
    glGetIntegerv(GL_MODELVIEW_STACK_DEPTH, i);
    CHECK(i[0] == 32, "%s: a stack of %d", part, i[0]);
    glGetIntegerv(GL_VIEWPORT, i);
    CHECK(!i[0] && !i[1] && i[2] == W && i[3] == H, "%s: the first viewport %d x %d", part, i[2], i[3]);
    glEnable(0x1234);
    ERROR_IS(GL_INVALID_ENUM);
    glLineWidth(-1);
    glEnable(0x1234);
    ERROR_IS(GL_INVALID_VALUE);                 /* the first stays */
    ERROR_IS(GL_NO_ERROR);
    glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPopClientAttrib();
    glGetIntegerv(GL_UNPACK_ALIGNMENT, i);
    CHECK(i[0] == 4, "%s: glPopClientAttrib: %d", part, i[0]);
}

static void t_texgen(void)
{
    static const GLfloat s[] = { 1.0f / 32, 0, 0, 0 }, t[] = { 0, 1.0f / 32, 0, 0 };
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, four);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glEnable(GL_TEXTURE_2D);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, s);
    glTexGenfv(GL_T, GL_EYE_PLANE, t);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glRectf(0, 0, 64, 32);
    PIXEL(8, 8, 0xFF0000);
    PIXEL(24, 8, 0x00FF00);
    PIXEL(8, 24, 0x0000FF);
    PIXEL(40, 8, 0xFF0000);
}

/* a palette for textures: SE lists the extension, and so do we */
static void t_palette(void)
{
    typedef void (WINAPI *table)(GLenum, GLenum, GLsizei, GLenum, GLenum, const void *);
    table set = (table)(void *)wglGetProcAddress("glColorTableEXT");
    CHECK(set != NULL, "%s: glColorTableEXT", part);
    if (!set)
        return;
    static const BYTE index[] = { 1, 2, 2, 1 };
    BYTE pal[256 * 4];
    memset(pal, 0, sizeof pal);
    pal[4] = 255;
    pal[9] = 255;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, 0x80E5, 2, 2, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, index);
    set(GL_TEXTURE_2D, GL_RGB, 256, GL_RGBA, GL_UNSIGNED_BYTE, pal);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glEnable(GL_TEXTURE_2D);
    ERROR_IS(GL_NO_ERROR);
    box(0, 0, 32, 32, 0);
    PIXEL(8, 8, 0xFF0000);
    PIXEL(24, 8, 0x00FF00);
    pal[6] = 255;                               /* another palette, the same picture */
    set(GL_TEXTURE_2D, GL_RGB, 256, GL_RGBA, GL_UNSIGNED_BYTE, pal);
    box(0, 0, 32, 32, 0);
    PIXEL(8, 8, 0xFF00FF);
}

/* ------------------------------------------------------------ contexts */

static int format_for(HDC h, DWORD flags, int type, int bits)
{
    PIXELFORMATDESCRIPTOR d = { .nSize = sizeof d, .nVersion = 1, .dwFlags = PFD_SUPPORT_OPENGL | flags, .iPixelType = (BYTE)type, .cColorBits = (BYTE)bits,
                                .cDepthBits = 16 };
    int f = ChoosePixelFormat(h, &d);
    CHECK(f && SetPixelFormat(h, f, &d), "%s: a format: %d", part, f);
    return f;
}

/* the palette that a format asks for, as programs make it */
static void palette_for(HDC h, int f)
{
    PIXELFORMATDESCRIPTOR d;
    DescribePixelFormat(h, f, sizeof d, &d);
    if (!(d.dwFlags & PFD_NEED_PALETTE))
        return;
    struct { WORD version, n; PALETTEENTRY e[256]; } p = { 0x300, 256, { { 0, 0, 0, 0 } } };
    for (int i = 0; i < 256; i++) {
        p.e[i].peRed = (BYTE)((i >> d.cRedShift & 7) * 255 / 7);
        p.e[i].peGreen = (BYTE)((i >> d.cGreenShift & 7) * 255 / 7);
        p.e[i].peBlue = (BYTE)((i >> d.cBlueShift & 3) * 85);
    }
    SelectPalette(h, CreatePalette((LOGPALETTE *)&p), FALSE);
    RealizePalette(h);
}

static void view(void)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, W, 0, H, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}

static void swaps(void)
{
    part = "swap";
    HGLRC rc = wglCreateContext(dc);
    wglMakeCurrent(dc, rc);
    view();
    color(0x00FF00);
    box(0, 0, W, 24, 0);
    COLORREF before = GetPixel(dc, 8, 40);
    CHECK(SwapBuffers(dc), "SwapBuffers");
    CHECK((GetPixel(dc, 8, 40) & 0xF0F0F0) == 0x00F000, "the lower half on the screen: %lx, before %lx", GetPixel(dc, 8, 40), before);
    CHECK(!(GetPixel(dc, 8, 8) & 0xF0F0F0), "the upper half: %lx", GetPixel(dc, 8, 8));
    glDrawBuffer(GL_FRONT);
    color(0xFF0000);
    box(0, 24, W, H, 0);
    glFlush();
    CHECK((GetPixel(dc, 8, 8) & 0xF0F0F0) == 0x0000F0, "the front buffer: %lx", GetPixel(dc, 8, 8));
    CHECK((GetPixel(dc, 8, 40) & 0xF0F0F0) == 0x00F000, "and the rest of it: %lx", GetPixel(dc, 8, 40));
    /* the window grows */
    SetWindowPos(win, NULL, 0, 0, W * 2, H * 2, SWP_NOMOVE | SWP_NOZORDER);
    glDrawBuffer(GL_BACK);
    glViewport(0, 0, W * 2, H * 2);
    glClear(GL_COLOR_BUFFER_BIT);
    color(0x0000FF);
    box(W / 2, 0, W, H, 0);
    CHECK(SwapBuffers(dc), "SwapBuffers");
    CHECK((GetPixel(dc, W * 2 - 8, 8) & 0xF0F0F0) == 0xF00000, "a larger window: %lx", GetPixel(dc, W * 2 - 8, 8));
    SetWindowPos(win, NULL, 0, 0, W, H, SWP_NOMOVE | SWP_NOZORDER);
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(rc);
}

static DWORD WINAPI draws(void *p)
{
    HGLRC rc = p;
    if (!wglMakeCurrent(dc, rc))
        return 1;
    glCallList(5);
    glFinish();
    DWORD c = at(4, 4);
    wglMakeCurrent(NULL, NULL);
    return like(c, 0xFF0000) ? 0 : 2;
}

static void shared(void)
{
    part = "shared lists";
    HGLRC a = wglCreateContext(dc), b = wglCreateContext(dc);
    CHECK(wglShareLists(a, b), "wglShareLists");
    wglMakeCurrent(dc, a);
    view();
    glNewList(5, GL_COMPILE);
    color(0xFF0000);
    box(0, 0, 16, 16, 0);
    glEndList();
    glBindTexture(GL_TEXTURE_2D, 7);
    glDisable(GL_DITHER);
    wglMakeCurrent(NULL, NULL);
    CHECK(wglCopyContext(a, b, GL_ALL_ATTRIB_BITS), "wglCopyContext");
    CHECK(wglDeleteContext(a), "the first goes");
    wglMakeCurrent(dc, b);
    CHECK(glIsList(5) && glIsTexture(7) && !glIsEnabled(GL_DITHER), "the second has all: %d %d %d", glIsList(5), glIsTexture(7), glIsEnabled(GL_DITHER));
    view();
    wglMakeCurrent(NULL, NULL);
    DWORD id, r = 99;
    HANDLE t = CreateThread(NULL, 0, draws, b, 0, &id);
    WaitForSingleObject(t, INFINITE);
    GetExitCodeThread(t, &r);
    CloseHandle(t);
    CHECK(!r, "drawn in another thread: %lu", r);
    wglDeleteContext(b);
}

/* into DIBs of other depths than the screen's, with GDI beside it */
static void bitmaps(void)
{
    static const int depths[] = { 32, 24, 16, 8 };
    HDC all[4];
    for (int i = 0; i < 4; i++) {
        struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } b;
        memset(&b, 0, sizeof b);
        b.h.biSize = sizeof b.h;
        b.h.biWidth = 40;
        b.h.biHeight = 30;
        b.h.biPlanes = 1;
        b.h.biBitCount = (WORD)depths[i];
        for (int k = 0; k < 256; k++) {         /* 3 bits of red, 3 of green, 2 of blue */
            b.c[k].rgbRed = (BYTE)((k & 7) * 255 / 7);
            b.c[k].rgbGreen = (BYTE)((k >> 3 & 7) * 255 / 7);
            b.c[k].rgbBlue = (BYTE)((k >> 6) * 85);
        }
        BYTE *bits = NULL;
        HDC m = all[i] = CreateCompatibleDC(dc);
        HBITMAP h = CreateDIBSection(m, (BITMAPINFO *)&b, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        HGDIOBJ old = SelectObject(m, h);
        part = "bitmap";
        format_for(m, PFD_DRAW_TO_BITMAP | PFD_SUPPORT_GDI, PFD_TYPE_RGBA, depths[i]);
        HGLRC rc = wglCreateContext(m);
        CHECK(rc != NULL, "%d bits: wglCreateContext", depths[i]);
        CHECK(wglMakeCurrent(m, rc), "%d bits: wglMakeCurrent", depths[i]);
        GLint v[4] = { 0, 0, 0, 0 };
        glGetIntegerv(GL_VIEWPORT, v);
        CHECK(v[2] == 40 && v[3] == 30, "%d bits: a viewport of %d x %d", depths[i], v[2], v[3]);
        glClear(GL_COLOR_BUFFER_BIT);
        color(0x00FF00);
        glRectf(-1, -1, 0, 0);
        glFinish();
        COLORREF c = GetPixel(m, 5, 25), d = GetPixel(m, 30, 5);
        CHECK((c & 0xF0F0F0) == 0x00F000 && !(d & 0xF0F0F0), "%d bits: drawn %lx %lx", depths[i], c, d);
        wglMakeCurrent(NULL, NULL);
        CHECK(wglDeleteContext(rc), "%d bits: wglDeleteContext", depths[i]);
        SelectObject(m, old);
        DeleteObject(h);
    }
    /* not before: SE gives a new DC with the handle of a deleted one its format */
    for (int i = 0; i < 4; i++)
        DeleteDC(all[i]);
}

/* colour indices */
static void indices(void)
{
    part = "indices";
    HWND w = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "GLSOFT", WS_POPUP | WS_VISIBLE, 200, 0, W, H, NULL, NULL, NULL, NULL);
    HDC d = GetDC(w);
    int f = format_for(d, PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER, PFD_TYPE_COLORINDEX, 8);
    CHECK(f == 8, "indices: format %d", f);
    HGLRC rc = wglCreateContext(d);
    CHECK(rc && wglMakeCurrent(d, rc), "indices: a context");
    GLboolean rgb = 1;
    glGetBooleanv(GL_RGBA_MODE, &rgb);
    CHECK(!rgb, "indices: GL_RGBA_MODE");
    glClearIndex(3);
    view();
    glIndexi(9);
    box(0, 0, 32, 32, 0);
    BYTE v[2] = { 0, 0 };
    glReadPixels(31, 4, 2, 1, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, v);
    CHECK(v[0] == 9 && v[1] == 3, "indices: %d %d", v[0], v[1]);
    CHECK(SwapBuffers(d), "indices: SwapBuffers");
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(rc);
    DestroyWindow(w);
}

void WINAPI __attribute__((force_align_arg_pointer)) start(void)
{
    static const struct { const char *name; void (*run)(void); } parts[] = {
        { "depth", t_depth }, { "stencil", t_stencil }, { "blending", t_blend }, { "masks", t_masks }, { "textures", t_texture },
        { "pixels", t_formats }, { "lights", t_light }, { "fog", t_fog }, { "primitives", t_primitives }, { "offset", t_offset },
        { "lists", t_lists }, { "arrays", t_arrays }, { "evaluators", t_eval }, { "feedback", t_feedback }, { "accumulation", t_accum },
        { "state", t_state }, { "texture coordinates", t_texgen }, { "palettes", t_palette },
    };
    test_start();
    win = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "GLSOFT", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, NULL, NULL);
    dc = GetDC(win);
    int bits = GetDeviceCaps(dc, BITSPIXEL);
    near_enough = bits == 8 && !on_w98rw ? 74 : bits <= 16 ? 9 : 2;     /* we keep 16 bits for a screen of 8 */
    part = "a window";
    int f = format_for(dc, PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, bits);
    note("%d bits a pixel, format %d", bits, f);
    palette_for(dc, f);
    for (int i = 0; i < (int)(sizeof parts / sizeof *parts); i++) {
        HGLRC rc = wglCreateContext(dc);
        part = parts[i].name;
        CHECK(rc && wglMakeCurrent(dc, rc), "%s: a context", part);
        view();
        parts[i].run();
        GLenum e = glGetError();
        CHECK(!e, "%s: an error at the end: %x", part, e);
        wglMakeCurrent(NULL, NULL);
        CHECK(wglDeleteContext(rc), "%s: wglDeleteContext", part);
    }
    swaps();
    shared();
    bitmaps();
    indices();
    DestroyWindow(win);
    if (first_fail)
        note("%d of %d checks: FAIL", fails, check_no);
    else
        note("%d checks: PASS", check_no);
    finish(first_fail);
}
