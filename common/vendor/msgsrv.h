/* W98RW vendor API: the message server (kernel/appy.c), the process of
 * 16-bit Windows (W16RUN /MSGSRV, w16/msgsrv16.c) that runs what VxDs ask
 * of the SHELL device at application time.
 *
 * MSGSRV_STEP takes the answer to the last request in EBX (and ECX) and
 * returns the next one in EBX, with its operands in the caller's struct
 * msgsrv_req at ESI; MSGSRV_NONE when there is nothing to do.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_VENDOR_MSGSRV_H
#define W98RW_VENDOR_MSGSRV_H

#define W98RW_MSGSRV_REGISTER          0x470   /* the calling thread is the server */
#define W98RW_MSGSRV_STEP              0x471
#define W98RW_MSGSRV_CLAIM             0x472   /* EBX = 1: a server is wanted, start it (once) */
/* Exclusive end of this dispatch range. */
#define W98RW_MSGSRV_LIMIT             0x473

/* requests: operands, answer */
#define MSGSRV_NONE 0
#define MSGSRV_POST 1           /* a = window, b = message, c = wParam, d = lParam: BOOL */
#define MSGSRV_CALL 2           /* dll ("": a is a 16:16 address), proc or ordinal b, n bytes of args: DX:AX */
#define MSGSRV_LOAD 3           /* dll: the 16-bit instance handle, or an error below 32 */
#define MSGSRV_FREE 4           /* a = instance handle */
#define MSGSRV_PROC 5           /* a = instance handle, proc or ordinal b: 16:16 address */
#define MSGSRV_ALLOC 6          /* a = bytes: 16:16 address, linear address in ECX */
#define MSGSRV_UNALLOC 7        /* a = 16:16 address */
#define MSGSRV_SLEEP 8          /* a = ms: the callback waits, others run */
#define MSGSRV_TELL 9           /* to every top-level window: b = message, c = wParam, d = lParam */

#define MSGSRV_ARGS 1024        /* what a call can pass (our choice) */

struct msgsrv_req {
    unsigned a, b, c, d, n;
    char dll[260], proc[128];
    unsigned char args[MSGSRV_ARGS];
};

#endif
