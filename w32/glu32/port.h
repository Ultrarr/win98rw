/* Included before every file of SGI's GLU (THIRD_PARTY.md) in GLU32.DLL:
 * OpenGL 1.2's names that its mipmaps know, and the C functions that
 * Windows 98's MSVCRT.DLL does not have.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GLU32_PORT_H
#define GLU32_PORT_H
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <gluos.h>                      /* windows.h without GDI: its Arc and others are class names here */
#include <GL/gl.h>
#include <GL/glext.h>
/* only for OpenGL's version; MinGW's strtod is one of its own library */
#ifdef __cplusplus
extern "C"
#endif
double glu_version(const char *);
#define strtod(s, end) glu_version(s)
#endif
