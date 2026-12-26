/* SPDX-License-Identifier: GPL-2.0-or-later
 * W98RW vendor API function numbers in EAX. */
#ifndef W98RW_VENDOR_PROCESS_H
#define W98RW_VENDOR_PROCESS_H

/* Address spaces, file mappings and thread context (kernel/dpmi/vendor.inc, kernel/fmap.c). */
#define W98RW_AS_CREATE                0x300
#define W98RW_AS_SWITCH                0x301
#define W98RW_AS_FREE                  0x302
#define W98RW_AS_CURRENT               0x303
#define W98RW_ALLOC_SHARED             0x304
#define W98RW_SET_COMMIT               0x305
#define W98RW_FMAP_MAP                 0x306
#define W98RW_FMAP_DIRTY               0x307
#define W98RW_FMAP_STATS               0x308
#define W98RW_THREAD_CONTEXT           0x309

/* Threads, exceptions and scheduling (kernel/dpmi/vendor.inc). */
#define W98RW_THREAD_CREATE            0x310
#define W98RW_THREAD_EXIT              0x311
#define W98RW_YIELD                    0x312
#define W98RW_THREAD_CURRENT           0x313
#define W98RW_THREAD_TERMINATE         0x314
#define W98RW_THREAD_SET_RUNNABLE      0x315
#define W98RW_SET_EXCEPTION_HANDLER    0x316
#define W98RW_CONTINUE_EXCEPTION       0x317
#define W98RW_WAIT                     0x318
#define W98RW_WAIT_ABOUT               0x20     /* ECX: the time may be a PIT period late */
#define W98RW_WAIT_KEYS                0x40     /* ECX: it reads the input queue then, EDX = the next event's number */
#define W98RW_WAIT_FRONT               0x80     /* ECX: and has the active window */
#define W98RW_WAIT_INPUT               0x100    /* ECX: the queue's next event wakes it, EDX = its number; bit 0 means nothing then */
#define W98RW_WAKE                     0x319
#define W98RW_WAKE_AND_WAIT            0x31A
#define W98RW_WAKE_AND_SWITCH          0x31B
#define W98RW_SCHED_HINT               0x31C
#define W98RW_THREAD_SET_PRIORITY      0x31D
#define W98RW_SET_WIN16_INT21          0x31E
#define W98RW_SET_TIMER_PERIOD         0x31F

/* DOS handover and virtual memory (kernel/dosrun.c, kernel/dpmi/vendor.inc). */
#define W98RW_DOSRUN_ARM               0x320
#define W98RW_DOSRUN_INFO              0x321
#define W98RW_QUERY_COMMIT             0x322
#define W98RW_QUERY_BLOCK              0x323
#define W98RW_COPY_PROCESS_MEMORY      0x324
#define W98RW_SET_OPEN_CODE            0x325
#define W98RW_FMAP_TOUCH               0x326
#define W98RW_TAKE_TURN                0x327
#define W98RW_SET_ACCESS               0x328
#define W98RW_FMAP_DISC                0x329
#define W98RW_MEM_ROOM                 0x32A
#define W98RW_WRITE_WATCH              0x32B
#define W98RW_MEM_STATUS               0x32C
#define W98RW_COLD_AHEAD               0x32D
#define W98RW_SET_FRONT                0x32E

/* In the vec of the exception block KERNEL32 gets for a page fault: the page
 * could not be read from its file or the swap file; the CD it comes from is
 * not in its drive (329h says which one). */
#define W98RW_EXC_IN_PAGE              0x1000
#define W98RW_EXC_DISC                 0x2000

/* The size of the spare stack whose top W98RW_SET_EXCEPTION_HANDLER gets in ECX. */
/* in the TEB, while a thread runs on a Win16 stack: its flat ESP, below
 * which its own stack is free; an exception in 16-bit code is delivered
 * there (w16/thunk.S writes it) */
#define W98RW_TEB_FLAT_ESP            0x1CC
/* and the thread's id there, for W16HOST's way into the display driver */
#define W98RW_TEB_TID                 0x1D0
/* and the key of the message that the program's DispatchMessage works on, or 0;
 * the bit of the hint page's word for it (kernel/cold.c) */
#define W98RW_TEB_COLD                0x1D4
#define W98RW_COLD_BIT(key)            (1u << ((key) >> 27))
#define W98RW_SPARE_STACK              0x4000

#endif
