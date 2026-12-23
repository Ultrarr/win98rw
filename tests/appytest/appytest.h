/* What APPYTST.VXD hands to APPYTEST.EXE. SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef APPYTEST_H
#define APPYTEST_H

#define APPY_START 1
#define APPY_READ 2
#define APPY_MSG 0x0405                 /* WM_USER + 5 */

/* an event: when (0 not yet, else 1, 2, ... in the order they came) and
 * the arguments the callback got */
struct appy_event { unsigned seq, a, b; };

struct appy_results {
    unsigned seq;                       /* events so far */
    unsigned finished;                  /* the long callback returned */
    unsigned in_call;                   /* the VxD waits in _SHELL_CallDll now */
    unsigned available;                 /* _SHELL_QueryAppyTimeAvailable */
    unsigned slice, slice_set, slice_back;
    unsigned ddbs, ddb_first, ddb_self; /* the device list: length, first is the VMM, we are in it */
    unsigned timer_ok, thread;
    /* Begin_Nest_V86_Exec: the client's EFLAGS before, in and after the
     * nesting, INT 12h's answer, a far call's */
    unsigned nest_before, nest_in, nest_after, nest_kb, nest_far, nest_same;
    struct appy_event never, main, ring0, timeout, late, nested, post, badpost, badpost2, null, timer;
    /* from the callback at application time */
    unsigned available_in, h, h_missing;
    unsigned p_name, p_ord, p_missing;
    unsigned r_name, r_ord, r_raw, r_missing_dll, r_missing_proc;
    unsigned s_ptr, s_lin, s_text, s_result;    /* LMEM_STRING */
    unsigned z_ptr, z_lin, z_or;                /* LMEM_ZEROINIT */
    unsigned sleep, enabled, refused;
};
#endif
