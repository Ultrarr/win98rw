/* W98RW vendor API: a DOS program that a Win32 process runs in a DOS VM of
 * its own (kernel/dosstd.c): its standard handles, its exit code.
 *
 * EBX = the VM, ECX = the key that DOSSTD_ATTACH gave, EAX = 0 or an
 * error. The process waits for work with 318h, ECX = DOSSTD_WAIT, EDX = the
 * hint page's dosstd as it was before the last step.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_VENDOR_DOSSTD_H
#define W98RW_VENDOR_DOSSTD_H

#define W98RW_DOSSTD_ATTACH            0x490   /* ESI -> struct dosstd_attach: ECX = the key; the program starts */
#define W98RW_DOSSTD_STEP              0x491   /* ESI -> struct dosstd_step: what is to be done */
#define W98RW_DOSSTD_INPUT             0x492   /* ESI = data, EDX = bytes, EDI = 1 at the end of the input: what a step asked for */
#define W98RW_DOSSTD_DONE              0x493   /* after DOSSTD_ENDED: the VM may go */
/* Exclusive end of this dispatch range. */
#define W98RW_DOSSTD_LIMIT             0x494

#define DOSSTD_WAIT 0x200               /* 318h ECX */

/* what a standard handle of the DOS program is */
#define DOSSTD_CON  0                   /* the VM's own screen and keyboard */
#define DOSSTD_FILE 1                   /* a disk file: it has a position and a size */
#define DOSSTD_PIPE 2                   /* a stream without them */

#define DOSSTD_COLS 80
#define DOSSTD_ROWS 25
struct dosstd_attach {
    unsigned kind[3], pos[3], size[3];
    const unsigned short *cells;        /* the text screen to start with (80 x 25), or NULL */
    unsigned cx, cy;                    /* its cursor */
};

#define DOSSTD_OUT_MAX 0x10400          /* the most output one step returns */
struct dosstd_step {
    void *out;                          /* in: DOSSTD_OUT_MAX bytes */
    unsigned bad;                       /* in: bit per handle that cannot be written any more */
    unsigned what;                      /* DOSSTD_* below */
    unsigned out_n;                     /* bytes at out: struct dosstd_rec, its data, the next one */
    unsigned in_n, in_pos;              /* DOSSTD_WANT_*: how many bytes, from where in a file */
    unsigned code;                      /* DOSSTD_ENDED: its exit code */
    unsigned at[3];                     /* then: where it left the pointer of a file, ~0: where the handle's is */
};
#define DOSSTD_WANT_READ 1              /* in_n bytes: of a pipe what is there, at least one */
#define DOSSTD_WANT_LINE 2              /* up to the end of a line */
#define DOSSTD_WANT_PEEK 4              /* what is there now, maybe nothing */
#define DOSSTD_ENDED     8
#define DOSSTD_GONE      16             /* the VM is not there any more */

struct dosstd_rec {
    unsigned pos;                       /* where in the file */
    unsigned short n;                   /* bytes that follow; 0: the file ends here */
    unsigned char h;                    /* 1 standard output, 2 standard error */
    unsigned char seek;                 /* the program moved the file pointer to pos */
};

#endif
