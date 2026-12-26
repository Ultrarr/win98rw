/* OPENGL32.DLL: OpenGL's own functions. Each goes to the same function of
 * the context that is current in the thread, without a comparison and
 * without touching the arguments: a game calls them many thousand times a
 * frame.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "opengl32.h"

DWORD gl_slot;

/* gl_none is the table of a thread without a context. gl_slot says where
 * the distance to the thread's table is, 0 for that one. */
__asm__(".text\n"
        ".macro glfunc name, bytes\n"
        "    .balign 16\n"
        "    .globl _gl\\name\\()@\\bytes\n"
        "_gl\\name\\()@\\bytes:\n"
        "    movl _gl_slot, %eax\n"
        "    movl %fs:(%eax), %eax\n"
        "    jmp *_gl_none + glofs(%eax)\n"
        "    .set glofs, glofs + 4\n"
        ".endm\n"
        ".macro glnone bytes\n"
        "gl_none_\\bytes:\n"
        "    xorl %eax, %eax\n"
        "    ret $\\bytes\n"
        ".endm\n"
        ".set glofs, 0\n");
#define GL(name, bytes) __asm__("glfunc " #name ", " #bytes);
#include "glfuncs.h"
#undef GL

__asm__(".irp bytes, 0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 48, 56\n"
        "    glnone \\bytes\n"
        ".endr\n"
        "gl_none_error:\n"              /* glGetError: GL_INVALID_OPERATION */
        "    movl $0x502, %eax\n"
        "    ret\n"
        ".section .rdata, \"dr\"\n"
        ".balign 4\n"
        ".globl _gl_none\n"
        "_gl_none:\n");
#define GL(name, bytes) __asm__(".ifc " #name ", GetError\n.long gl_none_error\n.else\n.long gl_none_" #bytes "\n.endif");
#include "glfuncs.h"
#undef GL
__asm__(".text");

EXPORT DWORD WINAPI glDebugEntry(DWORD a, DWORD b) { return 0; }
