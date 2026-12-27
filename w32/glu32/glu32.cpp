/* GLU32.DLL (docs/cleanroom/opengl.md "GLU32"): what SGI's GLU does not
 * bring along: Windows' own function, memory and the start of the DLL.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <math.h>
#include <stdlib.h>
#include <windows.h>
#include <GL/gl.h>
#include <GL/glu.h>

void *operator new(size_t n) { return malloc(n); }
void *operator new[](size_t n) { return malloc(n); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }

extern "C" {
/* its version is the one of Windows 98 SE's, which programs look at */
const GLubyte *APIENTRY gluGetString(GLenum name)
{
    return (const GLubyte *)(name == GLU_VERSION ? "1.2.2.0 win98rw" : name == GLU_EXTENSIONS ? "GL_EXT_bgra" : NULL);
}

void __cxa_pure_virtual(void) { abort(); }

/* what GCC makes of a sin and a cos of the same angle */
void sincos(double x, double *s, double *c)
{
    __asm__("fsincos" : "=t"(*c), "=u"(*s) : "0"(x));
}

/* MinGW's import library has these two only as data, for its own library;
 * the float ones are not in Windows 98's MSVCRT.DLL */
extern double (*_imp__floor)(double), (*_imp__ceil)(double);
double floor(double x) { return _imp__floor(x); }
double ceil(double x) { return _imp__ceil(x); }
float floorf(float x) { return (float)_imp__floor(x); }
float ceilf(float x) { return (float)_imp__ceil(x); }

/* the number that a version string like "1.1.0" begins with */
double glu_version(const char *s)
{
    double v = 0, unit = 1;
    for (; *s >= '0' && *s <= '9'; s++)
        v = v * 10 + (*s - '0');
    if (*s == '.')
        while (*++s >= '0' && *s <= '9')
            v += (*s - '0') * (unit /= 10);
    return v;
}

/* the names of the errors in UTF-16: one after another, each once */
const wchar_t *APIENTRY gluErrorUnicodeStringEXT(GLenum e)
{
    static struct text {
        const GLubyte *of;
        wchar_t s[80];
    } made[64];
    const GLubyte *a = gluErrorString(e);
    for (unsigned i = 0; a && i < sizeof made / sizeof *made; i++) {
        struct text *t = &made[i];
        if (!t->of) {
            for (int k = 0; a[k] && k < 79; k++)
                t->s[k] = a[k];
            t->of = a;
        }
        if (t->of == a)
            return t->s;
    }
    return NULL;
}

/* what the licence wants in every copy; read, so that the linker keeps it */
extern const volatile char glu_notice[];
const volatile char glu_notice[] = "GLU: Copyright (C) 1991-2000 Silicon Graphics, Inc., SGI Free Software License B, http://oss.sgi.com/projects/FreeB/";

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return glu_notice[0] != 0; }
}
