/* What APPYTST.VXD hands to APPYTEST.EXE. SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef APPYTEST_H
#define APPYTEST_H

#define APPY_START 1
#define APPY_READ 2
#define APPY_MSG 0x0405                 /* WM_USER + 5 */

/* APPY_START's input: the window for the posted messages, one that is
 * gone, ring-0 handles of an automatic and a manual event, and this
 * program's path */
struct appy_start { unsigned hwnd, gone, ev, manual; char path[260]; };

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
    /* VWIN32's waits: 0 the handle, 102h timed out */
    unsigned w_unset, w_set, w_taken, w_second, w_all_out, w_all, w_all_after;
    unsigned in_wait, w_ring3;          /* waits for the event APPYTEST sets */
    unsigned told;                      /* CONFIGMG_Broadcast_Device_Change_Message, twice */
    unsigned x_missing, x_self;         /* _SHELL_ShellExecute */
    unsigned in_box, box, box_resp;     /* VWIN32_SysErrorBox: 2 back, what it returned */
};
#endif
