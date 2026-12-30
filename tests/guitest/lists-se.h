/* SPDX-License-Identifier: GPL-2.0-or-later
 * What Windows 98 SE gave for each text of tests/guitest/lists.c, in order
 * (LISTTEST.EXE there prints them, docs/testing/win32.md). */
static const char *const wants_se[] = {
    /* single */
    "[-1 a-1 c0 t0] [-1 a-1 c0 t0] click1 SETFOCUS / SELCHANGE [1 a1 c1 t0] again / SELCHANGE [1 a1 c1 t0] ctrl3 / "
    "SELCHANGE [3 a3 c3 t0] shift0 / SELCHANGE [0 a0 c0 t0] both4 / SELCHANGE [4 a4 c4 t0] ctrl4 / SELCHANGE [4 a4 "
    "c4 t0] drag [0 a0 c0 t0] cap=1 [2 a2 c2 t0] [1 a1 c1 t0] [6 a6 c6 t1] [2 a2 c2 t1] SELCHANGE [2 a2 c2 t1] cap=0 "
    "dbl DBLCLK / [2 a2 c2 t1] far [7 a7 c7 t2] [8 a8 c8 t3] [2 a2 c2 t2] SELCHANGE [2 a2 c2 t2] dbl DBLCLK / [2 a2 "
    "c2 t2] lost SELCANCEL [4 a4 c4 t2] [4 a4 c4 t2] focus SELCHANGE KILLFOCUS cap=0 [3 a3 c3 t2]",
    /* click below the items */
    "below SETFOCUS / [-1 a-1 c0 t0] [-1 a-1 c0 t0] empty / [-1 a-1 c0 t0]",
    /* multiple */
    "[0 a-1 c0 t0:] [0 a-1 c0 t0:] click1 SETFOCUS / SELCHANGE [1 a1 c1 t0:1] again / SELCHANGE [1 a1 c1 t0:] ctrl3 "
    "/ SELCHANGE [3 a3 c3 t0:3] shift0 / SELCHANGE [0 a0 c0 t0:0,3] both4 / SELCHANGE [4 a4 c4 t0:0,3,4] ctrl4 / "
    "SELCHANGE [4 a4 c4 t0:0,3] drag [0 a0 c0 t0:3] cap=1 [2 a0 c2 t0:3] [1 a0 c1 t0:3] [6 a0 c6 t1:3] [2 a0 c2 "
    "t1:3] SELCHANGE [2 a0 c2 t1:3] cap=0 dbl DBLCLK / [2 a0 c2 t1:3] far [7 a1 c7 t2:1,3] [8 a1 c8 t3:1,3] [2 a1 c2 "
    "t2:1,3] SELCHANGE [2 a1 c2 t2:1,3] dbl DBLCLK / [2 a1 c2 t2:1,3] lost SELCANCEL [4 a4 c4 t2:1,3,4] [4 a4 c4 "
    "t2:1,3,4] focus SELCHANGE KILLFOCUS cap=0 [3 a3 c3 t2:1,4]",
    /* click below the items */
    "below SETFOCUS / [0 a-1 c0 t0:] [0 a-1 c0 t0:] empty / [0 a-1 c0 t0:]",
    /* extended */
    "[0 a-1 c0 t0:] [0 a-1 c0 t0:] click1 SETFOCUS / SELCHANGE [1 a1 c1 t0:1] again / SELCHANGE [1 a1 c1 t0:1] ctrl3 "
    "/ SELCHANGE [3 a3 c3 t0:1,3] shift0 / SELCHANGE [0 a3 c0 t0:0,1,2,3] both4 / SELCHANGE [4 a3 c4 t0:3,4] ctrl4 / "
    "SELCHANGE [4 a4 c4 t0:3] drag [0 a0 c0 t0:0] cap=1 [2 a0 c2 t0:0] [1 a0 c1 t0:0] [6 a0 c6 t1:0] [2 a0 c2 t1:0] "
    "SELCHANGE [2 a0 c2 t1:0,1,2] cap=0 dbl DBLCLK / [2 a0 c2 t1:0,1,2] far [7 a1 c7 t2:1] [8 a1 c8 t3:1] [2 a1 c2 "
    "t2:1] SELCHANGE [2 a1 c2 t2:1,2] dbl DBLCLK / [2 a1 c2 t2:1,2] lost SELCANCEL [4 a4 c4 t2:4] [4 a4 c4 t2:4] "
    "focus SELCHANGE KILLFOCUS cap=0 [3 a3 c3 t2:3]",
    /* click below the items */
    "below SETFOCUS / [0 a-1 c0 t0:] [0 a-1 c0 t0:] empty / [0 a-1 c0 t0:]",
    /* nosel */
    "[-1 a-1 c0 t0] [-1 a-1 c0 t0] click1 SETFOCUS / SELCHANGE [1 a1 c1 t0] again / SELCHANGE [1 a1 c1 t0] ctrl3 / "
    "SELCHANGE [3 a3 c3 t0] shift0 / SELCHANGE [0 a0 c0 t0] both4 / SELCHANGE [4 a4 c4 t0] ctrl4 / SELCHANGE [4 a4 "
    "c4 t0] drag [0 a0 c0 t0] cap=1 [2 a2 c2 t0] [1 a1 c1 t0] [6 a6 c6 t1] [2 a2 c2 t1] SELCHANGE [2 a2 c2 t1] cap=0 "
    "dbl DBLCLK / [2 a2 c2 t1] far [7 a7 c7 t2] [8 a8 c8 t3] [2 a2 c2 t2] SELCHANGE [2 a2 c2 t2] dbl DBLCLK / [2 a2 "
    "c2 t2] lost SELCANCEL [4 a4 c4 t2] [4 a4 c4 t2] focus SELCHANGE KILLFOCUS cap=0 [3 a3 c3 t2]",
    /* click below the items */
    "below SETFOCUS / [-1 a-1 c0 t0] [-1 a-1 c0 t0] empty / [-1 a-1 c0 t0]",
    /* both */
    "[0 a-1 c0 t0:] [0 a-1 c0 t0:] click1 SETFOCUS / SELCHANGE [1 a1 c1 t0:1] again / SELCHANGE [1 a1 c1 t0:1] ctrl3 "
    "/ SELCHANGE [3 a3 c3 t0:1,3] shift0 / SELCHANGE [0 a3 c0 t0:0,1,2,3] both4 / SELCHANGE [4 a3 c4 t0:3,4] ctrl4 / "
    "SELCHANGE [4 a4 c4 t0:3] drag [0 a0 c0 t0:0] cap=1 [2 a0 c2 t0:0] [1 a0 c1 t0:0] [6 a0 c6 t1:0] [2 a0 c2 t1:0] "
    "SELCHANGE [2 a0 c2 t1:0,1,2] cap=0 dbl DBLCLK / [2 a0 c2 t1:0,1,2] far [7 a1 c7 t2:1] [8 a1 c8 t3:1] [2 a1 c2 "
    "t2:1] SELCHANGE [2 a1 c2 t2:1,2] dbl DBLCLK / [2 a1 c2 t2:1,2] lost SELCANCEL [4 a4 c4 t2:4] [4 a4 c4 t2:4] "
    "focus SELCHANGE KILLFOCUS cap=0 [3 a3 c3 t2:3]",
    /* click below the items */
    "below SETFOCUS / [0 a-1 c0 t0:] [0 a-1 c0 t0:] empty / [0 a-1 c0 t0:]",
    /* single */
    "SETFOCUS [-1 a-1 c0 t0] down SELCHANGE [0 a0 c0 t0] down SELCHANGE [1 a1 c1 t0] up SELCHANGE [0 a0 c0 t0] next "
    "SELCHANGE [4 a4 c4 t0] next SELCHANGE [8 a8 c8 t4] prior SELCHANGE [4 a4 c4 t4] end SELCHANGE [19 a19 c19 t15] "
    "down [19 a19 c19 t15] home SELCHANGE [0 a0 c0 t0] up [0 a0 c0 t0] right SELCHANGE [1 a1 c1 t0] left SELCHANGE "
    "[0 a0 c0 t0] space [0 a0 c0 t0] space [0 a0 c0 t0] shift-down SELCHANGE [1 a1 c1 t0] shift-down SELCHANGE [2 a2 "
    "c2 t0] shift-up SELCHANGE [1 a1 c1 t0] shift-space [1 a1 c1 t0] ctrl-down SELCHANGE [2 a2 c2 t0] ctrl-space [2 "
    "a2 c2 t0] ctrl-/ [2 a2 c2 t0] ctrl-\\ [2 a2 c2 t0] return [2 a2 c2 t0] escape [2 a2 c2 t0] shift-f8 down "
    "SELCHANGE [3 a3 c3 t0] space [3 a3 c3 t0] down SELCHANGE [4 a4 c4 t0] shift-f8 down SELCHANGE [5 a5 c5 t1] 'f' "
    "SELCHANGE [5 a5 c5 t1] 'f' SELCHANGE [5 a5 c5 t1] 'A' SELCHANGE [0 a0 c0 t0] '~' [0 a0 c0 t0] '1' [0 a0 c0 t0] "
    "code=129",
    /* multiple */
    "SETFOCUS [0 a-1 c0 t0:] down SELCHANGE [1 a-1 c1 t0:] down SELCHANGE [2 a-1 c2 t0:] up SELCHANGE [1 a-1 c1 t0:] "
    "next SELCHANGE [5 a-1 c5 t1:] next SELCHANGE [9 a-1 c9 t5:] prior SELCHANGE [5 a-1 c5 t5:] end SELCHANGE [19 "
    "a-1 c19 t15:] down SELCHANGE [19 a-1 c19 t15:] home SELCHANGE [0 a-1 c0 t0:] up SELCHANGE [0 a-1 c0 t0:] right "
    "SELCHANGE [1 a-1 c1 t0:] left SELCHANGE [0 a-1 c0 t0:] space SELCHANGE [0 a0 c0 t0:0] space SELCHANGE [0 a0 c0 "
    "t0:] shift-down SELCHANGE [1 a0 c1 t0:] shift-down SELCHANGE [2 a0 c2 t0:] shift-up SELCHANGE [1 a0 c1 t0:] "
    "shift-space SELCHANGE [1 a1 c1 t0:1] ctrl-down SELCHANGE [2 a1 c2 t0:1] ctrl-space SELCHANGE [2 a2 c2 t0:1,2] "
    "ctrl-/ [2 a2 c2 t0:1,2] ctrl-\\ [2 a2 c2 t0:1,2] return [2 a2 c2 t0:1,2] escape [2 a2 c2 t0:1,2] shift-f8 down "
    "SELCHANGE [3 a2 c3 t0:1,2] space SELCHANGE [3 a3 c3 t0:1,2,3] down SELCHANGE [4 a3 c4 t0:1,2,3] shift-f8 down "
    "SELCHANGE [5 a3 c5 t1:1,2,3] 'f' SELCHANGE [5 a3 c5 t1:1,2,3] 'f' SELCHANGE [5 a3 c5 t1:1,2,3] 'A' SELCHANGE [0 "
    "a3 c0 t0:1,2,3] '~' [0 a3 c0 t0:1,2,3] '1' [0 a3 c0 t0:1,2,3] code=129",
    /* extended */
    "SETFOCUS [0 a-1 c0 t0:] down SELCHANGE [1 a1 c1 t0:1] down SELCHANGE [2 a2 c2 t0:2] up SELCHANGE [1 a1 c1 t0:1] "
    "next SELCHANGE [5 a5 c5 t1:5] next SELCHANGE [9 a9 c9 t5:9] prior SELCHANGE [5 a5 c5 t5:5] end SELCHANGE [19 "
    "a19 c19 t15:19] down SELCHANGE [19 a19 c19 t15:19] home SELCHANGE [0 a0 c0 t0:0] up SELCHANGE [0 a0 c0 t0:0] "
    "right SELCHANGE [1 a1 c1 t0:1] left SELCHANGE [0 a0 c0 t0:0] space SELCHANGE [0 a0 c0 t0:0] space SELCHANGE [0 "
    "a0 c0 t0:0] shift-down SELCHANGE [1 a0 c1 t0:0,1] shift-down SELCHANGE [2 a0 c2 t0:0,1,2] shift-up SELCHANGE [1 "
    "a0 c1 t0:0,1] shift-space SELCHANGE [1 a0 c1 t0:0,1] ctrl-down SELCHANGE [2 a2 c2 t0:2] ctrl-space SELCHANGE [2 "
    "a2 c2 t0:2] ctrl-/ SELCHANGE [2 a2 c2 t0:0,1,2,3,4,5,6,7,8,9] ctrl-\\ SELCHANGE [2 a2 c2 t0:2] return [2 a2 c2 "
    "t0:2] escape [2 a2 c2 t0:2] shift-f8 down SELCHANGE [3 a2 c3 t0:2] space SELCHANGE [3 a3 c3 t0:2,3] down "
    "SELCHANGE [4 a3 c4 t0:2,3] shift-f8 down SELCHANGE [5 a5 c5 t1:5] 'f' SELCHANGE [5 a5 c5 t1:5] 'f' SELCHANGE [5 "
    "a5 c5 t1:5] 'A' SELCHANGE [0 a0 c0 t0:0] '~' [0 a0 c0 t0:0] '1' [0 a0 c0 t0:0] code=129",
    /* nosel */
    "SETFOCUS [-1 a-1 c0 t0] down SELCHANGE [0 a0 c0 t0] down SELCHANGE [1 a1 c1 t0] up SELCHANGE [0 a0 c0 t0] next "
    "SELCHANGE [4 a4 c4 t0] next SELCHANGE [8 a8 c8 t4] prior SELCHANGE [4 a4 c4 t4] end SELCHANGE [19 a19 c19 t15] "
    "down [19 a19 c19 t15] home SELCHANGE [0 a0 c0 t0] up [0 a0 c0 t0] right SELCHANGE [1 a1 c1 t0] left SELCHANGE "
    "[0 a0 c0 t0] space [0 a0 c0 t0] space [0 a0 c0 t0] shift-down SELCHANGE [1 a1 c1 t0] shift-down SELCHANGE [2 a2 "
    "c2 t0] shift-up SELCHANGE [1 a1 c1 t0] shift-space [1 a1 c1 t0] ctrl-down SELCHANGE [2 a2 c2 t0] ctrl-space [2 "
    "a2 c2 t0] ctrl-/ [2 a2 c2 t0] ctrl-\\ [2 a2 c2 t0] return [2 a2 c2 t0] escape [2 a2 c2 t0] shift-f8 down "
    "SELCHANGE [3 a3 c3 t0] space [3 a3 c3 t0] down SELCHANGE [4 a4 c4 t0] shift-f8 down SELCHANGE [5 a5 c5 t1] 'f' "
    "SELCHANGE [5 a5 c5 t1] 'f' SELCHANGE [5 a5 c5 t1] 'A' SELCHANGE [0 a0 c0 t0] '~' [0 a0 c0 t0] '1' [0 a0 c0 t0] "
    "code=129",
    /* both */
    "SETFOCUS [0 a-1 c0 t0:] down SELCHANGE [1 a1 c1 t0:1] down SELCHANGE [2 a2 c2 t0:2] up SELCHANGE [1 a1 c1 t0:1] "
    "next SELCHANGE [5 a5 c5 t1:5] next SELCHANGE [9 a9 c9 t5:9] prior SELCHANGE [5 a5 c5 t5:5] end SELCHANGE [19 "
    "a19 c19 t15:19] down SELCHANGE [19 a19 c19 t15:19] home SELCHANGE [0 a0 c0 t0:0] up SELCHANGE [0 a0 c0 t0:0] "
    "right SELCHANGE [1 a1 c1 t0:1] left SELCHANGE [0 a0 c0 t0:0] space SELCHANGE [0 a0 c0 t0:0] space SELCHANGE [0 "
    "a0 c0 t0:0] shift-down SELCHANGE [1 a0 c1 t0:0,1] shift-down SELCHANGE [2 a0 c2 t0:0,1,2] shift-up SELCHANGE [1 "
    "a0 c1 t0:0,1] shift-space SELCHANGE [1 a0 c1 t0:0,1] ctrl-down SELCHANGE [2 a2 c2 t0:2] ctrl-space SELCHANGE [2 "
    "a2 c2 t0:2] ctrl-/ SELCHANGE [2 a2 c2 t0:0,1,2,3,4,5,6,7,8,9] ctrl-\\ SELCHANGE [2 a2 c2 t0:2] return [2 a2 c2 "
    "t0:2] escape [2 a2 c2 t0:2] shift-f8 down SELCHANGE [3 a2 c3 t0:2] space SELCHANGE [3 a3 c3 t0:2,3] down "
    "SELCHANGE [4 a3 c4 t0:2,3] shift-f8 down SELCHANGE [5 a5 c5 t1:5] 'f' SELCHANGE [5 a5 c5 t1:5] 'f' SELCHANGE [5 "
    "a5 c5 t1:5] 'A' SELCHANGE [0 a0 c0 t0:0] '~' [0 a0 c0 t0:0] '1' [0 a0 c0 t0:0] code=129",
    /* wants keys */
    "down vkey(28,0) SELCHANGE [0 a0 c0 t0] 'g' SELCHANGE [6 a6 c6 t2] return vkey(D,6) [6 a6 c6 t2] code=129",
    /* wants keys */
    "down vkey(28,0) [-1 a-1 c0 t0] 'g' SELCHANGE [6 a6 c6 t2] return vkey(D,6) [6 a6 c6 t2] code=129",
    /* wants keys */
    "down vkey(28,0) SELCHANGE [7 a7 c7 t3] 'g' SELCHANGE [6 a6 c6 t3] return vkey(D,6) SELCHANGE [7 a7 c7 t3] "
    "code=129",
    /* wants keys, owner-drawn */
    "measure(2,1,0,h16) down vkey(28,0) SELCHANGE [0 a0 c0 t0] 'g' char(67,0) [0 a0 c0 t0] return vkey(D,0) [0 a0 c0 "
    "t0] code=129",
    /* wants keys, owner-drawn */
    "measure(2,1,0,h16) down vkey(28,0) [-1 a-1 c0 t0] 'g' char(67,0) [-1 a-1 c0 t0] return vkey(D,0) [-1 a-1 c0 t0] "
    "code=129",
    /* wants keys, owner-drawn */
    "measure(2,1,0,h16) down vkey(28,0) SELCHANGE [7 a7 c7 t4] 'g' char(67,7) SELCHANGE [7 a7 c7 t4] return "
    "vkey(D,7) SELCHANGE [7 a7 c7 t4] code=129",
    /* single */
    "cur=-1 [-1 a-1 c0 t0] [-1 a-1 c0 t0] cur=3 [3 a-1 c3 t0] setsel=-1 [3 a-1 c3 t0] setsel=-1 [3 a-1 c3 t0] "
    "setsel=-1 [3 a-1 c3 t0] setsel=-1 setsel=-1 [3 a-1 c3 t0] count=-1 ins=0 [4 a-1 c3 t0] ins=5 [4 a-1 c3 t0] "
    "ins=-1 ins=12 [4 a-1 c3 t0] del=12 [3 a-1 c3 t0] del=11 [3 a-1 c3 t0] del=10 [3 a-1 c3 t0] del=9 [-1 a-1 c2 t0] "
    "caret=0 [-1 a-1 c7 t3] caret=0 [-1 a-1 c2 t2] caret=-1 [-1 a-1 c2 t2] caret=-1 [-1 a-1 c2 t2] anchor=0 [-1 a4 "
    "c2 t2] anchor=-1 [-1 a4 c2 t2] anchor=-1 [-1 a4 c2 t2] cur=-1 [-1 a4 c2 t2] del=-1 [-1 a4 c2 t2] cur=-1 [-1 a4 "
    "c2 t2] cur=-1 [-1 a4 c2 t2] select=-1 [-1 a4 c2 t2] select=-1 [-1 a4 c2 t2] range=-1 [-1 a4 c2 t2] range=-1 [-1 "
    "a4 c2 t2] range=-1 [-1 a4 c2 t2] rangeex=-1 [-1 a4 c2 t2] rangeex=-1 [-1 a4 c2 t2] rangeex=-1 [-1 a4 c2 t2] "
    "all=-1 [-1 a4 c2 t2] getsel=0 getsel=-1 getsel=-1 reset=1 [-1 a4 c0 t0] del=-1 text=-1 len=-1 data=-1",
    /* multiple */
    "cur=-1 [0 a-1 c0 t0:] [0 a-1 c0 t0:] cur=-1 [0 a-1 c0 t0:] setsel=0 [3 a3 c3 t0:3] setsel=0 [5 a5 c5 t1:3,5] "
    "setsel=0 [5 a5 c5 t1:5] setsel=-1 setsel=-1 [5 a5 c5 t1:5] count=1 ins=0 [5 a5 c5 t1:6] ins=5 [5 a5 c5 t1:7] "
    "ins=-1 ins=12 [5 a5 c5 t1:7] del=12 [5 a-1 c5 t1:6] del=11 [4 a-1 c4 t1:5] del=10 [3 a-1 c3 t1:4] del=9 [2 a-1 "
    "c2 t1:3] caret=0 [7 a-1 c7 t3:3] caret=0 [2 a-1 c2 t2:3] caret=-1 [2 a-1 c2 t2:3] caret=-1 [2 a-1 c2 t2:3] "
    "anchor=0 [2 a4 c2 t2:3] anchor=-1 [2 a4 c2 t2:3] anchor=-1 [2 a4 c2 t2:3] cur=-1 [2 a4 c2 t2:3] del=-1 [2 a4 c2 "
    "t2:3] cur=-1 [2 a4 c2 t2:3] cur=-1 [2 a4 c2 t2:3] select=-1 [2 a4 c2 t2:3] select=-1 [2 a4 c2 t2:3] range=0 [2 "
    "a4 c2 t2:1,2,3] range=0 [2 a4 c2 t2:1,2,3,5,6] range=0 [2 a4 c2 t2:1] rangeex=0 [2 a4 c2 t2:1,2,3,4] rangeex=0 "
    "[2 a4 c2 t2:4] rangeex=0 [2 a4 c2 t2:0,1,2,3,4,5,6,7,8] all=0 [2 a4 c2 t2:0,1,2,3,4,5,6,7,8] getsel=1 getsel=-1 "
    "getsel=-1 reset=1 [0 a4 c0 t0:] del=-1 text=-1 len=-1 data=-1",
    /* extended */
    "cur=-1 [0 a-1 c0 t0:] [0 a-1 c0 t0:] cur=-1 [0 a-1 c0 t0:] setsel=0 [3 a3 c3 t0:3] setsel=0 [5 a5 c5 t1:3,5] "
    "setsel=0 [5 a5 c5 t1:5] setsel=-1 setsel=-1 [5 a5 c5 t1:5] count=1 ins=0 [5 a5 c5 t1:6] ins=5 [5 a5 c5 t1:7] "
    "ins=-1 ins=12 [5 a5 c5 t1:7] del=12 [5 a-1 c5 t1:6] del=11 [4 a-1 c4 t1:5] del=10 [3 a-1 c3 t1:4] del=9 [2 a-1 "
    "c2 t1:3] caret=0 [7 a-1 c7 t3:3] caret=0 [2 a-1 c2 t2:3] caret=-1 [2 a-1 c2 t2:3] caret=-1 [2 a-1 c2 t2:3] "
    "anchor=0 [2 a4 c2 t2:3] anchor=-1 [2 a4 c2 t2:3] anchor=-1 [2 a4 c2 t2:3] cur=-1 [2 a4 c2 t2:3] del=-1 [2 a4 c2 "
    "t2:3] cur=-1 [2 a4 c2 t2:3] cur=-1 [2 a4 c2 t2:3] select=-1 [2 a4 c2 t2:3] select=-1 [2 a4 c2 t2:3] range=0 [2 "
    "a4 c2 t2:1,2,3] range=0 [2 a4 c2 t2:1,2,3,5,6] range=0 [2 a4 c2 t2:1] rangeex=0 [2 a4 c2 t2:1,2,3,4] rangeex=0 "
    "[2 a4 c2 t2:4] rangeex=0 [2 a4 c2 t2:0,1,2,3,4,5,6,7,8] all=0 [2 a4 c2 t2:0,1,2,3,4,5,6,7,8] getsel=1 getsel=-1 "
    "getsel=-1 reset=1 [0 a4 c0 t0:] del=-1 text=-1 len=-1 data=-1",
    /* nosel */
    "cur=-1 [-1 a-1 c0 t0] [-1 a-1 c0 t0] cur=3 [3 a-1 c3 t0] setsel=-1 [3 a-1 c3 t0] setsel=-1 [3 a-1 c3 t0] "
    "setsel=-1 [3 a-1 c3 t0] setsel=-1 setsel=-1 [3 a-1 c3 t0] count=-1 ins=0 [4 a-1 c3 t0] ins=5 [4 a-1 c3 t0] "
    "ins=-1 ins=12 [4 a-1 c3 t0] del=12 [3 a-1 c3 t0] del=11 [3 a-1 c3 t0] del=10 [3 a-1 c3 t0] del=9 [-1 a-1 c2 t0] "
    "caret=0 [-1 a-1 c7 t3] caret=0 [-1 a-1 c2 t2] caret=-1 [-1 a-1 c2 t2] caret=-1 [-1 a-1 c2 t2] anchor=0 [-1 a4 "
    "c2 t2] anchor=-1 [-1 a4 c2 t2] anchor=-1 [-1 a4 c2 t2] cur=-1 [-1 a4 c2 t2] del=-1 [-1 a4 c2 t2] cur=-1 [-1 a4 "
    "c2 t2] cur=-1 [-1 a4 c2 t2] select=-1 [-1 a4 c2 t2] select=-1 [-1 a4 c2 t2] range=-1 [-1 a4 c2 t2] range=-1 [-1 "
    "a4 c2 t2] range=-1 [-1 a4 c2 t2] rangeex=-1 [-1 a4 c2 t2] rangeex=-1 [-1 a4 c2 t2] rangeex=-1 [-1 a4 c2 t2] "
    "all=-1 [-1 a4 c2 t2] getsel=0 getsel=-1 getsel=-1 reset=1 [-1 a4 c0 t0] del=-1 text=-1 len=-1 data=-1",
    /* both */
    "cur=-1 [0 a-1 c0 t0:] [0 a-1 c0 t0:] cur=-1 [0 a-1 c0 t0:] setsel=0 [3 a3 c3 t0:3] setsel=0 [5 a5 c5 t1:3,5] "
    "setsel=0 [5 a5 c5 t1:5] setsel=-1 setsel=-1 [5 a5 c5 t1:5] count=1 ins=0 [5 a5 c5 t1:6] ins=5 [5 a5 c5 t1:7] "
    "ins=-1 ins=12 [5 a5 c5 t1:7] del=12 [5 a-1 c5 t1:6] del=11 [4 a-1 c4 t1:5] del=10 [3 a-1 c3 t1:4] del=9 [2 a-1 "
    "c2 t1:3] caret=0 [7 a-1 c7 t3:3] caret=0 [2 a-1 c2 t2:3] caret=-1 [2 a-1 c2 t2:3] caret=-1 [2 a-1 c2 t2:3] "
    "anchor=0 [2 a4 c2 t2:3] anchor=-1 [2 a4 c2 t2:3] anchor=-1 [2 a4 c2 t2:3] cur=-1 [2 a4 c2 t2:3] del=-1 [2 a4 c2 "
    "t2:3] cur=-1 [2 a4 c2 t2:3] cur=-1 [2 a4 c2 t2:3] select=-1 [2 a4 c2 t2:3] select=-1 [2 a4 c2 t2:3] range=0 [2 "
    "a4 c2 t2:1,2,3] range=0 [2 a4 c2 t2:1,2,3,5,6] range=0 [2 a4 c2 t2:1] rangeex=0 [2 a4 c2 t2:1,2,3,4] rangeex=0 "
    "[2 a4 c2 t2:4] rangeex=0 [2 a4 c2 t2:0,1,2,3,4,5,6,7,8] all=0 [2 a4 c2 t2:0,1,2,3,4,5,6,7,8] getsel=1 getsel=-1 "
    "getsel=-1 reset=1 [0 a4 c0 t0:] del=-1 text=-1 len=-1 data=-1",
    /* letters */
    "'a' [1 a1 c1 t0] 'a' [2 a2 c2 t0] 'a' [3 a3 c3 t0] 'a' [4 a4 c4 t0] 'a' [1 a1 c1 t0] 'b' [0 a0 c0 t0] 'b' [0 a0 "
    "c0 t0] [-1 a0 c5 t0] 'a' [1 a1 c1 t0] [-1 a1 c2 t0] down [2 a2 c2 t0] up [4 a4 c4 t0]",
    /* deleting */
    "del=8 [3 a-1 c4 t0] del=8 [4 a-1 c4 t0:3] del=8 [3 a-1 c4 t0] del=8 [4 a-1 c4 t0:3] del=8 [-1 a3 c3 t0] del=8 "
    "[3 a3 c3 t0:] del=8 [4 a3 c4 t0] del=8 [4 a3 c4 t0:4] del=8 [4 a3 c4 t0] del=8 [4 a3 c4 t0:4]",
    /* whole items */
    "w(10,10,100x80/100x80) v-(0-0,p1,0,1) w(10,10,100x80/100x80) v-(0-2,p3,0,1) at(5,40)=2 at(5,60)=10002 "
    "at(5,300)=10002 at(5,-9)=10000 at(500,60)=10002 rect=0 (0,-16,100,0) rect=1 (0,32,100,48) rect=-1 (0,0,0,0) "
    "rect=-1 (0,0,0,0) set=0 [-1 a-1 c0 t0] w(10,10,100x80/84x80) v+(0-5,p5,0,1) v+(0-19,p5,0,1) set=0 [-1 a-1 c0 "
    "t2] v+(0-19,p5,2,1) set=0 [-1 a-1 c0 t15] v+(0-19,p5,15,1) set=-1 [-1 a-1 c0 t15] set=-1 [-1 a-1 c0 t15] cur=10 "
    "[10 a-1 c10 t10] cur=11 [11 a-1 c11 t10] cur=3 [3 a-1 c3 t3] cur=19 [19 a-1 c19 t15] cur=0 [0 a-1 c0 t0] [0 a-1 "
    "c0 t1] [0 a-1 c0 t5] [0 a-1 c0 t1] [0 a-1 c0 t0] [0 a-1 c0 t15] [0 a-1 c0 t0] [0 a-1 c0 t6] [0 a-1 c0 t7] [0 "
    "a-1 c0 t10] [0 a-1 c0 t7] w(10,10,100x160/84x160) [0 a-1 c0 t7] v+(0-19,p10,7,1) height=0 "
    "w(10,10,100x160/84x160) [0 a-1 c0 t7] v+(0-19,p10,7,1) w(10,10,100x160/84x160) [0 a-1 c0 t4] [-1 a-1 c0 t0] "
    "v-(0-9,p10,0,1) [-1 a-1 c0 t0] v-(0-0,p1,0,1)",
    /* a part of an item */
    "w(10,10,100x88/100x88) v-(0-0,p1,0,1) w(10,10,100x88/100x88) v-(0-2,p3,0,1) at(5,40)=2 at(5,60)=10002 "
    "at(5,300)=10002 at(5,-9)=10000 at(500,60)=10002 rect=0 (0,-16,100,0) rect=1 (0,32,100,48) rect=-1 (0,0,0,0) "
    "rect=-1 (0,0,0,0) set=0 [-1 a-1 c0 t0] w(10,10,100x88/84x88) v+(0-5,p5,0,1) v+(0-19,p5,0,1) set=0 [-1 a-1 c0 "
    "t2] v+(0-19,p5,2,1) set=0 [-1 a-1 c0 t15] v+(0-19,p5,15,1) set=-1 [-1 a-1 c0 t15] set=-1 [-1 a-1 c0 t15] cur=10 "
    "[10 a-1 c10 t10] cur=11 [11 a-1 c11 t10] cur=3 [3 a-1 c3 t3] cur=19 [19 a-1 c19 t15] cur=0 [0 a-1 c0 t0] [0 a-1 "
    "c0 t1] [0 a-1 c0 t5] [0 a-1 c0 t1] [0 a-1 c0 t0] [0 a-1 c0 t15] [0 a-1 c0 t0] [0 a-1 c0 t6] [0 a-1 c0 t7] [0 "
    "a-1 c0 t10] [0 a-1 c0 t7] w(10,10,100x160/84x160) [0 a-1 c0 t7] v+(0-19,p10,7,1) height=0 "
    "w(10,10,100x160/84x160) [0 a-1 c0 t7] v+(0-19,p10,7,1) w(10,10,100x163/84x163) [0 a-1 c0 t4] [-1 a-1 c0 t0] "
    "v-(0-9,p10,0,1) [-1 a-1 c0 t0] v-(0-0,p1,0,1)",
    /* no bar */
    "w(10,10,100x80/100x80) v-(77-77,p77,77,0) w(10,10,100x80/100x80) v-(77-77,p77,77,0) at(5,40)=2 at(5,60)=10002 "
    "at(5,300)=10002 at(5,-9)=10000 at(500,60)=10002 rect=0 (0,-16,100,0) rect=1 (0,32,100,48) rect=-1 (0,0,0,0) "
    "rect=-1 (0,0,0,0) set=0 [-1 a-1 c0 t0] w(10,10,100x80/100x80) v-(77-77,p77,77,0) v-(77-77,p77,77,0) set=0 [-1 "
    "a-1 c0 t2] v-(77-77,p77,77,0) set=0 [-1 a-1 c0 t15] v-(77-77,p77,77,0) set=-1 [-1 a-1 c0 t15] set=-1 [-1 a-1 c0 "
    "t15] cur=10 [10 a-1 c10 t10] cur=11 [11 a-1 c11 t10] cur=3 [3 a-1 c3 t3] cur=19 [19 a-1 c19 t15] cur=0 [0 a-1 "
    "c0 t0] [0 a-1 c0 t1] [0 a-1 c0 t5] [0 a-1 c0 t1] [0 a-1 c0 t0] [0 a-1 c0 t15] [0 a-1 c0 t0] [0 a-1 c0 t6] [0 "
    "a-1 c0 t7] [0 a-1 c0 t7] [0 a-1 c0 t7] w(10,10,100x160/100x160) [0 a-1 c0 t7] v-(77-77,p77,77,0) height=0 "
    "w(10,10,100x160/100x160) [0 a-1 c0 t7] v-(77-77,p77,77,0) w(10,10,100x160/100x160) [0 a-1 c0 t4] [-1 a-1 c0 t0] "
    "v-(77-77,p77,77,0) [-1 a-1 c0 t0] v-(77-77,p77,77,0)",
    /* bar always */
    "w(10,10,100x80/84x80) v+(0-0,p1,0,1) w(10,10,100x80/84x80) v+(0-2,p3,0,1) at(5,40)=2 at(5,60)=10002 "
    "at(5,300)=10002 at(5,-9)=10000 at(500,60)=10002 rect=0 (0,-16,84,0) rect=1 (0,32,84,48) rect=-1 (0,0,0,0) "
    "rect=-1 (0,0,0,0) set=0 [-1 a-1 c0 t0] w(10,10,100x80/84x80) v+(0-5,p5,0,1) v+(0-19,p5,0,1) set=0 [-1 a-1 c0 "
    "t2] v+(0-19,p5,2,1) set=0 [-1 a-1 c0 t15] v+(0-19,p5,15,1) set=-1 [-1 a-1 c0 t15] set=-1 [-1 a-1 c0 t15] cur=10 "
    "[10 a-1 c10 t10] cur=11 [11 a-1 c11 t10] cur=3 [3 a-1 c3 t3] cur=19 [19 a-1 c19 t15] cur=0 [0 a-1 c0 t0] [0 a-1 "
    "c0 t1] [0 a-1 c0 t5] [0 a-1 c0 t1] [0 a-1 c0 t0] [0 a-1 c0 t15] [0 a-1 c0 t0] [0 a-1 c0 t6] [0 a-1 c0 t7] [0 "
    "a-1 c0 t10] [0 a-1 c0 t7] w(10,10,100x160/84x160) [0 a-1 c0 t7] v+(0-19,p10,7,1) height=0 "
    "w(10,10,100x160/84x160) [0 a-1 c0 t7] v+(0-19,p10,7,1) w(10,10,100x160/84x160) [0 a-1 c0 t4] [-1 a-1 c0 t0] "
    "v+(0-9,p10,0,1) [-1 a-1 c0 t0] v+(0-0,p1,0,1)",
    /* border */
    "w(10,10,100x66/98x64) v-(0-0,p1,0,1) w(10,10,100x66/98x64) v-(0-2,p3,0,1) at(5,40)=2 at(5,60)=10002 "
    "at(5,300)=10002 at(5,-9)=10000 at(500,60)=10002 rect=0 (0,-16,98,0) rect=1 (0,32,98,48) rect=-1 (0,0,0,0) "
    "rect=-1 (0,0,0,0) set=0 [-1 a-1 c0 t0] w(10,10,100x66/82x64) v+(0-5,p4,0,1) v+(0-19,p4,0,1) set=0 [-1 a-1 c0 "
    "t2] v+(0-19,p4,2,1) set=0 [-1 a-1 c0 t16] v+(0-19,p4,16,1) set=-1 [-1 a-1 c0 t16] set=-1 [-1 a-1 c0 t16] cur=10 "
    "[10 a-1 c10 t10] cur=11 [11 a-1 c11 t10] cur=3 [3 a-1 c3 t3] cur=19 [19 a-1 c19 t16] cur=0 [0 a-1 c0 t0] [0 a-1 "
    "c0 t1] [0 a-1 c0 t4] [0 a-1 c0 t1] [0 a-1 c0 t0] [0 a-1 c0 t16] [0 a-1 c0 t0] [0 a-1 c0 t6] [0 a-1 c0 t7] [0 "
    "a-1 c0 t10] [0 a-1 c0 t7] w(10,10,100x146/82x144) [0 a-1 c0 t7] v+(0-19,p9,7,1) height=0 "
    "w(10,10,100x146/82x144) [0 a-1 c0 t7] v+(0-19,p9,7,1) w(10,10,100x162/82x160) [0 a-1 c0 t4] [-1 a-1 c0 t0] "
    "v-(0-9,p10,0,1) [-1 a-1 c0 t0] v-(0-0,p1,0,1)",
    /* columns */
    "w(10,10,200x80/200x80) h-(0-100,p0,0,1) v-(0-100,p0,0,1) w(10,10,200x80/200x80) h-(0-100,p0,0,1) rect=1 "
    "(0,0,120,16) rect=1 (120,16,240,32) width=0 rect=1 (0,0,60,16) rect=1 (60,16,120,32) h-(0-100,p0,0,1) "
    "w(10,10,200x80/200x80) h-(0-100,p0,0,1) v-(0-100,p0,0,1) rect=1 (60,16,120,32) rect=0 (300,16,360,32) set=0 [-1 "
    "a-1 c0 t5] h-(0-100,p0,0,1) rect=1 (0,16,60,32) set=0 [-1 a-1 c0 t15] h-(0-100,p0,0,1) set=0 [-1 a-1 c0 t0] "
    "at(5,5)=0 at(70,20)=6 at(70,79)=9 at(199,5)=F at(-3,5)=10000 at(5,90)=10004 at(250,5)=1000F SETFOCUS right "
    "SELCHANGE [5 a5 c5 t0] right SELCHANGE [10 a10 c10 t0] down SELCHANGE [11 a11 c11 t0] left SELCHANGE [6 a6 c6 "
    "t0] next SELCHANGE [20 a20 c20 t10] next SELCHANGE [26 a26 c26 t15] prior SELCHANGE [12 a12 c12 t10] end "
    "SELCHANGE [26 a26 c26 t15] h-(0-100,p0,0,1) right [26 a26 c26 t15] home SELCHANGE [0 a0 c0 t0] cur=20 [20 a0 "
    "c20 t10] [20 a0 c20 t15] [20 a0 c20 t10] [20 a0 c20 t0] [20 a0 c20 t15] [20 a0 c20 t0] [20 a0 c20 t15] [20 a0 "
    "c20 t5] click / SELCHANGE [10 a10 c10 t5] w(10,10,200x112/200x112) [10 a10 c10 t0] h-(0-100,p0,0,1) rect=1 "
    "(180,80,240,96) h-(0-100,p0,0,1) at(5,5)=10000 at(100,5)=10000",
    /* columns */
    "w(10,10,200x80/200x80) h-(0-0,p1,0,1) v-(0-100,p0,0,1) w(10,10,200x80/200x64) h+(0-1,p1,0,1) rect=1 "
    "(0,0,120,16) rect=1 (120,32,240,48) width=0 rect=1 (0,0,60,16) rect=1 (60,16,120,32) h-(0-1,p2,0,1) "
    "w(10,10,200x80/200x64) h+(0-6,p3,0,1) v-(0-100,p0,0,1) rect=1 (60,32,120,48) rect=0 (360,32,420,48) set=0 [-1 "
    "a-1 c0 t4] h+(0-6,p3,1,1) rect=1 (0,32,60,48) set=0 [-1 a-1 c0 t16] h+(0-6,p3,4,1) set=0 [-1 a-1 c0 t0] "
    "at(5,5)=0 at(70,20)=5 at(70,79)=10007 at(199,5)=C at(-3,5)=10000 at(5,90)=10003 at(250,5)=1000C SETFOCUS right "
    "SELCHANGE [4 a4 c4 t0] right SELCHANGE [8 a8 c8 t0] down SELCHANGE [9 a9 c9 t0] left SELCHANGE [5 a5 c5 t0] "
    "next SELCHANGE [16 a16 c16 t8] next SELCHANGE [26 a26 c26 t16] prior SELCHANGE [15 a15 c15 t12] end SELCHANGE "
    "[26 a26 c26 t16] h+(0-6,p3,4,1) right [26 a26 c26 t16] home SELCHANGE [0 a0 c0 t0] cur=20 [20 a0 c20 t12] [20 "
    "a0 c20 t16] [20 a0 c20 t12] [20 a0 c20 t0] [20 a0 c20 t12] [20 a0 c20 t0] [20 a0 c20 t16] [20 a0 c20 t4] click "
    "/ SELCHANGE [8 a8 c8 t4] w(10,10,200x112/200x96) [8 a8 c8 t0] h+(0-4,p3,0,1) rect=0 (240,32,300,48) "
    "h-(0-0,p1,0,1) at(5,5)=10000 at(100,5)=10000",
    /* columns */
    "w(10,10,200x80/200x64) h+(0-0,p1,0,1) v-(0-100,p0,0,1) w(10,10,200x80/200x64) h+(0-1,p1,0,1) rect=1 "
    "(0,0,120,16) rect=1 (120,32,240,48) width=0 rect=1 (0,0,60,16) rect=1 (60,32,120,48) h+(0-1,p2,0,1) "
    "w(10,10,200x80/200x64) h+(0-6,p3,0,1) v-(0-100,p0,0,1) rect=1 (60,32,120,48) rect=0 (360,32,420,48) set=0 [0 "
    "a-1 c0 t4:] h+(0-6,p3,1,1) rect=1 (0,32,60,48) set=0 [0 a-1 c0 t16:] h+(0-6,p3,4,1) set=0 [0 a-1 c0 t0:] "
    "at(5,5)=0 at(70,20)=5 at(70,79)=10007 at(199,5)=C at(-3,5)=10000 at(5,90)=10003 at(250,5)=1000C SETFOCUS right "
    "SELCHANGE [4 a4 c4 t0:4] right SELCHANGE [8 a8 c8 t0:8] down SELCHANGE [9 a9 c9 t0:9] left SELCHANGE [5 a5 c5 "
    "t0:5] next SELCHANGE [16 a16 c16 t8:16] next SELCHANGE [26 a26 c26 t16:26] prior SELCHANGE [15 a15 c15 t12:15] "
    "end SELCHANGE [26 a26 c26 t16:26] h+(0-6,p3,4,1) right SELCHANGE [26 a26 c26 t16:26] home SELCHANGE [0 a0 c0 "
    "t0:0] cur=-1 [0 a0 c0 t0:0] [0 a0 c0 t4:0] [0 a0 c0 t0:0] [0 a0 c0 t0:0] [0 a0 c0 t12:0] [0 a0 c0 t0:0] [0 a0 "
    "c0 t16:0] [0 a0 c0 t4:0] click / SELCHANGE [8 a8 c8 t4:8] w(10,10,200x112/200x96) [8 a8 c8 t0:8] h+(0-4,p3,0,1) "
    "rect=0 (240,32,300,48) h+(0-0,p1,0,1) at(5,5)=10000 at(100,5)=10000",
    /* the width of a column */
    "rect=1 (120,16,240,32) rect=1 (120,0,240,13)",
    /* variable heights */
    "height=16 w(10,10,100x100/100x100) measure(2,1,0,h16,1) measure(2,1,1,h16,2) measure(2,1,2,h16,3) "
    "measure(2,1,3,h16,4) measure(2,1,4,h16,5) measure(2,1,5,h16,6) measure(2,1,6,h16,7) measure(2,1,7,h16,8) "
    "measure(2,1,8,h16,9) measure(2,1,9,h16,A) w(10,10,100x100/84x100) v+(0-9,p3,0,1) rect=1 (0,0,84,20) rect=1 "
    "(0,41,84,63) rect=0 (0,216,84,245) rect=-1 (0,0,0,0) rect=0 (0,0,84,0) rect=-1 (0,0,0,0) height=23 height=-1 "
    "at(5,5)=0 at(5,25)=1 at(5,99)=4 at(5,200)=10004 at(5,-1)=10000 at(200,5)=10000 set=0 [-1 a-1 c0 t3] rect=0 "
    "(0,-22,84,0) rect=1 (0,0,84,23) rect=1 (0,47,84,72) v+(0-9,p3,3,1) set=0 [-1 a-1 c0 t7] v+(0-9,p3,7,1) cur=0 [0 "
    "a-1 c0 t0] cur=9 [9 a-1 c9 t7] cur=3 [3 a-1 c3 t3] cur=7 [7 a-1 c7 t5] next [9 a9 c9 t7] prior [7 a7 c7 t7] "
    "prior [5 a5 c5 t5] next [7 a7 c7 t5] [7 a7 c7 t7] [7 a7 c7 t5] [7 a7 c7 t2] setheight=0 height=50 height=22 "
    "setheight=-1 setheight=-1 setheight=-1 text=4 data=2 find=4 find=4 select=4 delete(2,1,2,3) del=9 del=8 reset "
    "delete(2,1,7,A) delete(2,1,6,9) delete(2,1,5,8) delete(2,1,4,7) delete(2,1,3,6) delete(2,1,2,5) delete(2,1,1,4) "
    "delete(2,1,0,1) measure(2,1,0,h16,5) destroy delete(2,1,0,5)",
    /* fixed */
    "measure(2,1,0,h16) height=20 w(10,10,100x80/100x80) style=17 add=0 add=1 add=2 insert=1 setdata=1 setdata=-1 "
    "setdata=1 data=34 data=34 find=-1 select=-1 len=4 setheight=0 height=30 w(10,10,100x80/100x80) height=30 "
    "w(10,10,100x80/100x80) delete(2,1,0,22) del=3 destroy delete(2,1,2,22) delete(2,1,1,22) delete(2,1,0,22)",
    /* fixed with strings */
    "measure(2,1,0,h16) height=20 w(10,10,100x80/100x80) style=81 add=0 add=1 add=2 insert=1 setdata=1 setdata=-1 "
    "setdata=1 data=34 data=34 find=3 select=3 len=3 setheight=0 height=30 w(10,10,100x80/100x80) height=30 "
    "w(10,10,100x80/100x80) delete(2,1,0,22) del=3 destroy delete(2,1,2,22) delete(2,1,1,22) delete(2,1,0,22)",
    /* variable with strings */
    "height=16 w(10,10,100x90/100x90) style=97 measure(2,1,0,h16,FFFF) add=0 measure(2,1,1,h16,FFFF) add=1 "
    "measure(2,1,2,h16,FFFF) add=2 measure(2,1,1,h16,FFFF) insert=1 setdata=1 setdata=-1 setdata=1 data=34 data=34 "
    "find=3 select=3 len=3 setheight=0 height=30 w(10,10,100x90/100x90) height=30 w(10,10,100x90/100x90) "
    "delete(2,1,0,22) del=3 destroy delete(2,1,2,22) delete(2,1,1,22) delete(2,1,0,22)",
    /* strings */
    "height=16 w(10,10,100x80/100x80) style=1 add=0 add=1 add=2 insert=1 setdata=1 setdata=-1 setdata=1 data=34 "
    "data=34 find=3 select=3 len=3 setheight=0 height=30 w(10,10,100x80/100x80) height=13 w(10,10,100x78/100x78) "
    "delete(2,1,0,22) del=3 destroy delete(2,1,2,22) delete(2,1,1,22) delete(2,1,0,22)",
    /* fixed, sorted */
    "measure(2,1,0,h16) height=20 w(10,10,100x80/100x80) style=19 add=0 compare(2,0:FFFF,-1:FFFF) add=0 "
    "compare(2,0:FFFF,-1:FFFF) compare(2,1:FFFF,-1:FFFF) add=2 insert=1 setdata=1 setdata=-1 setdata=1 data=34 "
    "data=34 compare(2,-1:FFFF,0:22) compare(2,-1:FFFF,1:22) compare(2,-1:FFFF,2:22) compare(2,-1:FFFF,3:22) find=-1 "
    "compare(2,-1:FFFF,0:22) compare(2,-1:FFFF,1:22) compare(2,-1:FFFF,2:22) compare(2,-1:FFFF,3:22) select=-1 len=4 "
    "setheight=0 height=30 w(10,10,100x80/100x80) height=30 w(10,10,100x80/100x80) delete(2,1,0,22) del=3 destroy "
    "delete(2,1,2,22) delete(2,1,1,22) delete(2,1,0,22)",
    /* no data */
    "measure(2,1,0,h16) height=20 w(10,10,100x80/100x80) style=8209 add=0 add=1 add=2 insert=1 setdata=1 setdata=-1 "
    "setdata=1 data=34 data=34 find=-1 select=-1 len=4 setheight=0 height=30 w(10,10,100x80/100x80) height=30 "
    "w(10,10,100x80/100x80) delete(2,1,0,22) del=3 destroy delete(2,1,2,22) delete(2,1,1,22) delete(2,1,0,22)",
    /* drawing */
    "draw(2,0,a1,s0,0-84,0-20) draw(2,1,a1,s0,0-84,20-40) draw(2,2,a1,s0,0-84,40-60) draw(2,3,a1,s0,0-84,60-80) | "
    "focus draw(2,0,a4,s10,0-84,0-20) SETFOCUS ; | down draw(2,0,a4,s0,0-84,0-20) draw(2,0,a4,s10,0-84,0-20) "
    "draw(2,0,a4,s0,0-84,0-20) draw(2,0,a2,s1,0-84,0-20) draw(2,0,a4,s11,0-84,0-20) SELCHANGE ; | down "
    "draw(2,0,a4,s1,0-84,0-20) draw(2,1,a4,s10,0-84,20-40) draw(2,1,a4,s0,0-84,20-40) draw(2,0,a2,s0,0-84,0-20) "
    "draw(2,1,a2,s1,0-84,20-40) draw(2,1,a4,s11,0-84,20-40) SELCHANGE ; | click draw(2,1,a4,s1,0-84,20-40) "
    "draw(2,1,a2,s0,0-84,20-40) draw(2,0,a2,s1,0-84,0-20) draw(2,0,a4,s11,0-84,0-20) ; SELCHANGE ; | cursel "
    "draw(2,0,a4,s1,0-84,0-20) draw(2,0,a2,s0,0-84,0-20) draw(2,2,a2,s1,0-84,40-60) draw(2,2,a4,s11,0-84,40-60) ; | "
    "setsel ; | end draw(2,2,a4,s1,0-84,40-60) draw(2,5,a4,s10,0-84,100-120) draw(2,5,a4,s0,0-84,100-120) "
    "draw(2,2,a2,s0,0-84,40-60) draw(2,4,a1,s0,0-84,40-60) draw(2,5,a1,s1,0-84,60-80) draw(2,5,a4,s11,0-84,60-80) "
    "SELCHANGE ; | scroll draw(2,5,a4,s1,0-84,60-80) draw(2,1,a1,s0,0-84,0-20) draw(2,5,a4,s11,0-84,80-100) ; | add "
    "; | insert ; draw(2,5,a4,s0,0-84,80-100) draw(2,1,a1,s0,0-84,0-20) draw(2,2,a1,s0,0-84,20-40) "
    "draw(2,3,a1,s0,0-84,40-60) draw(2,4,a1,s0,0-84,60-80) draw(2,5,a4,s10,0-84,80-100) | delete delete(2,1,3,2) "
    "draw(2,5,a4,s1,0-84,80-100) draw(2,2,a1,s0,0-84,0-20) draw(2,3,a1,s0,0-84,20-40) draw(2,4,a1,s0,0-84,40-60) "
    "draw(2,5,a1,s1,0-84,60-80) draw(2,5,a4,s11,0-84,60-80) ; | kill draw(2,5,a4,s1,0-84,60-80) KILLFOCUS ; | "
    "disable ; draw(2,2,a1,s4,0-84,0-20) draw(2,3,a1,s4,0-84,20-40) draw(2,4,a1,s4,0-84,40-60) "
    "draw(2,5,a1,s5,0-84,60-80) | empty draw(2,-1,a4,s10,0-100,0-20) SETFOCUS ; draw(2,-1,a4,s0,0-100,0-20) "
    "draw(2,-1,a4,s10,0-100,0-20)",
    /* drawing, extended */
    "draw(2,0,a1,s0,0-84,0-20) draw(2,1,a1,s0,0-84,20-40) draw(2,2,a1,s0,0-84,40-60) draw(2,3,a1,s0,0-84,60-80) | "
    "focus draw(2,0,a4,s10,0-84,0-20) SETFOCUS ; | down draw(2,0,a4,s0,0-84,0-20) draw(2,1,a4,s10,0-84,20-40) "
    "draw(2,1,a4,s0,0-84,20-40) draw(2,1,a2,s1,0-84,20-40) draw(2,1,a4,s11,0-84,20-40) SELCHANGE ; | down "
    "draw(2,1,a4,s1,0-84,20-40) draw(2,2,a4,s10,0-84,40-60) draw(2,2,a4,s0,0-84,40-60) draw(2,1,a2,s0,0-84,20-40) "
    "draw(2,2,a2,s1,0-84,40-60) draw(2,2,a4,s11,0-84,40-60) SELCHANGE ; | click draw(2,2,a4,s1,0-84,40-60) "
    "draw(2,2,a2,s0,0-84,40-60) draw(2,0,a2,s1,0-84,0-20) draw(2,0,a4,s11,0-84,0-20) ; draw(2,0,a4,s1,0-84,0-20) "
    "draw(2,0,a4,s11,0-84,0-20) SELCHANGE ; | cursel ; | setsel draw(2,0,a4,s1,0-84,0-20) ; "
    "draw(2,3,a4,s1,0-84,60-80) draw(2,3,a1,s1,0-84,60-80) draw(2,3,a4,s11,0-84,60-80) | end "
    "draw(2,3,a4,s1,0-84,60-80) draw(2,5,a4,s10,0-84,100-120) draw(2,5,a4,s0,0-84,100-120) draw(2,0,a2,s0,0-84,0-20) "
    "draw(2,3,a2,s0,0-84,60-80) draw(2,4,a1,s0,0-84,40-60) draw(2,5,a1,s1,0-84,60-80) draw(2,5,a4,s11,0-84,60-80) "
    "SELCHANGE ; | scroll draw(2,5,a4,s1,0-84,60-80) draw(2,1,a1,s0,0-84,0-20) draw(2,5,a4,s11,0-84,80-100) ; | add "
    "; | insert ; draw(2,5,a4,s0,0-84,80-100) draw(2,1,a1,s0,0-84,0-20) draw(2,2,a1,s0,0-84,20-40) "
    "draw(2,3,a1,s0,0-84,40-60) draw(2,4,a1,s0,0-84,60-80) draw(2,5,a4,s10,0-84,80-100) | delete delete(2,1,3,2) "
    "draw(2,5,a4,s1,0-84,80-100) draw(2,2,a1,s0,0-84,0-20) draw(2,3,a1,s0,0-84,20-40) draw(2,4,a1,s0,0-84,40-60) "
    "draw(2,5,a1,s1,0-84,60-80) draw(2,5,a4,s11,0-84,60-80) ; | kill draw(2,5,a4,s1,0-84,60-80) KILLFOCUS ; | "
    "disable ; draw(2,2,a1,s4,0-84,0-20) draw(2,3,a1,s4,0-84,20-40) draw(2,4,a1,s4,0-84,40-60) "
    "draw(2,5,a1,s5,0-84,60-80) | empty draw(2,-1,a4,s10,0-100,0-20) SETFOCUS ; draw(2,-1,a4,s0,0-100,0-20) "
    "draw(2,-1,a4,s10,0-100,0-20)",
    /* drawing, multiple */
    "draw(2,0,a1,s0,0-84,0-20) draw(2,1,a1,s0,0-84,20-40) draw(2,2,a1,s0,0-84,40-60) draw(2,3,a1,s0,0-84,60-80) | "
    "focus draw(2,0,a4,s10,0-84,0-20) SETFOCUS ; | down draw(2,0,a4,s0,0-84,0-20) draw(2,1,a4,s10,0-84,20-40) "
    "draw(2,1,a4,s0,0-84,20-40) draw(2,1,a4,s10,0-84,20-40) SELCHANGE ; | down draw(2,1,a4,s0,0-84,20-40) "
    "draw(2,2,a4,s10,0-84,40-60) draw(2,2,a4,s0,0-84,40-60) draw(2,2,a4,s10,0-84,40-60) SELCHANGE ; | click "
    "draw(2,2,a4,s0,0-84,40-60) draw(2,0,a2,s1,0-84,0-20) draw(2,0,a4,s11,0-84,0-20) ; SELCHANGE ; | cursel ; | "
    "setsel draw(2,0,a4,s1,0-84,0-20) ; draw(2,3,a4,s1,0-84,60-80) draw(2,3,a1,s1,0-84,60-80) "
    "draw(2,3,a4,s11,0-84,60-80) | end draw(2,3,a4,s1,0-84,60-80) draw(2,5,a4,s10,0-84,100-120) "
    "draw(2,5,a4,s0,0-84,100-120) draw(2,4,a1,s0,0-84,40-60) draw(2,5,a1,s0,0-84,60-80) draw(2,5,a4,s10,0-84,60-80) "
    "SELCHANGE ; | scroll draw(2,5,a4,s0,0-84,60-80) draw(2,1,a1,s0,0-84,0-20) draw(2,5,a4,s10,0-84,80-100) ; | add "
    "; | insert ; draw(2,5,a4,s0,0-84,80-100) draw(2,1,a1,s0,0-84,0-20) draw(2,2,a1,s0,0-84,20-40) "
    "draw(2,3,a1,s0,0-84,40-60) draw(2,4,a1,s1,0-84,60-80) draw(2,5,a4,s10,0-84,80-100) | delete delete(2,1,3,2) "
    "draw(2,5,a4,s0,0-84,80-100) draw(2,2,a1,s0,0-84,0-20) draw(2,3,a1,s1,0-84,20-40) draw(2,4,a1,s0,0-84,40-60) "
    "draw(2,5,a1,s0,0-84,60-80) draw(2,5,a4,s10,0-84,60-80) ; | kill draw(2,5,a4,s0,0-84,60-80) KILLFOCUS ; | "
    "disable ; draw(2,2,a1,s4,0-84,0-20) draw(2,3,a1,s5,0-84,20-40) draw(2,4,a1,s4,0-84,40-60) "
    "draw(2,5,a1,s4,0-84,60-80) | empty draw(2,-1,a4,s10,0-100,0-20) SETFOCUS ; draw(2,-1,a4,s0,0-100,0-20) "
    "draw(2,-1,a4,s10,0-100,0-20)",
    /* text */
    "ink(2,0) bar(0,16,120,32) chosen(2,16)",
    /* tabs */
    "ink(2,0) bar(0,16,120,32) chosen(2,16) tabs=1 ink(2,0) tabs=1 ink(2,0)",
    /* a tab without tab stops */
    "ink(2,0) bar(0,16,120,32) chosen(2,16)",
    /* disabled */
    "ink(2,0) gray(2,0) bar(9999,9999,-1,-1)",
    /* columns */
    "ink(0,0) bar(0,16,120,32) chosen(0,16)",
    /* the parent's colours */
    "text(2,0) brush(0,0,120,80)",
    /* sorted */
    "=0 =0 =0 =3 =3 =3 =6 =0 =1 =1 =1 =7 =7 =0 =1 =2 =3 =4  |  x | 1 | 10 | 2 | a_b | aB | ab | a-b | alpha | Alpha "
    "| beta | it's | Zed | [a] | [-c-] | [dir] | [-z-] |",
    /* found */
    "a:5,6,5,-1,-1 AL:9,9,9,-1,-1 alpha:9,9,9,9,9 dir:16,16,16,-1,-1 c:15,15,15,-1,-1 [:14,14,14,-1,-1 "
    "-c:-1,-1,-1,-1,-1 z:13,13,13,-1,-1 :-1,-1,-1,-1,-1 IT:12,12,12,-1,-1 1:2,2,2,2,2 null=-1",
    /* no horizontal bar */
    "extent=0 h-(77-77,p77,77,0) extent=300 w(10,10,100x80/100x80) storage=100 storage=100 locale=1 locale=1 "
    "locale=1033 locale=-1",
    /* horizontal bar */
    "h-(0-0,p1,0,1) w(10,10,100x80/84x80) extent=0 h+(0-299,p84,0,1) v+(0-9,p4,0,1) w(10,10,100x80/84x64) rect=1 "
    "(0,0,84,16) rect=1 (0,32,84,48) h+(0-299,p84,8,1) rect=1 (0,0,92,16) h+(0-299,p84,64,1) h+(0-299,p84,216,1) "
    "rect=1 (0,16,300,32) h+(0-299,p84,33,1) h+(0-299,p84,25,1) right h+(0-299,p84,25,1) [-1 a-1 c0 t0] left "
    "h+(0-299,p84,25,1) [-1 a-1 c0 t0] cur=9 [9 a-1 c9 t6] set=-1 [9 a-1 c9 t6] extent=0 h-(0-49,p50,0,1) "
    "v+(0-9,p5,5,1) w(10,10,100x80/84x80) [9 a-1 c9 t5]",
    /* sizes */
    "plain (10,10,100x80/100x80) (10,10,100x64/100x64) (10,10,100x52/100x52) h=13 (10,10,100x65/100x65) style=20480 "
    "ex=0 text=4 border (10,10,100x82/98x80) (10,10,100x66/98x64) (10,10,100x54/98x52) h=13 (10,10,100x67/98x65) "
    "style=20608 ex=0 text=4 edge (10,10,100x84/96x80) (10,10,100x68/96x64) (10,10,100x56/96x52) h=13 "
    "(10,10,100x69/96x65) style=20480 ex=512 text=4 bar (10,10,100x84/96x80) (10,10,100x68/96x64) "
    "(10,10,100x56/96x52) h=13 (10,10,100x69/96x65) style=20480 ex=512 text=4 exact (10,10,100x80/100x80) "
    "(10,10,100x64/100x64) (10,10,100x52/100x52) h=13 (10,10,100x65/100x65) style=20480 ex=0 text=4 small "
    "(10,10,100x0/100x0) (10,10,100x64/100x64) (10,10,100x52/100x52) h=13 (10,10,100x65/100x65) style=20480 ex=0 "
    "text=4 no integral (10,10,100x90/100x90) (10,10,100x75/100x75) (10,10,100x75/100x75) h=13 (10,10,100x75/100x75) "
    "style=20480 ex=0 text=4 columns (10,10,100x80/100x80) (10,10,100x64/100x64) (10,10,100x52/100x52) h=13 "
    "(10,10,100x65/100x65) style=20480 ex=0 text=4 fixed (10,10,100x80/100x80) (10,10,100x60/100x60) "
    "(10,10,100x60/100x60) h=20 (10,10,100x60/100x60) style=20480 ex=0 text=4 both edges (10,10,100x86/94x80) "
    "(10,10,100x70/94x64) (10,10,100x58/94x52) h=13 (10,10,100x71/94x65) style=20608 ex=512 text=4",
    /* class */
    "bits =136 =2 =139 =2",
    /* simple */
    "w(10,10,100x100/100x100) style=1342177793 ex=0 item(3,3,97,21) button(0,0,0,0) state=32768 own=3 "
    "edit(13,13,94x18/94x18) 50000300/0,id1001,ours list(10,34,100x68/96x64) 54008041/200,id1000,ours ComboLBox "
    "extra=2 class=2056 top=0 dropped(10,10,110,110) h=18 h=16 width=-1 seth=0 w(10,10,100x94/100x94) "
    "item(3,3,97,21) button(0,0,0,0) state=32768 own=3 edit(13,13,94x18/94x18) list(10,34,100x68/96x64) seth=0 "
    "list(10,34,100x68/96x64) dropped(10,10,110,104) w(10,10,100x94/100x94) item(3,3,97,18) button(0,0,0,0) "
    "state=32768 own=3 edit(13,13,94x15/94x15) list(10,31,100x69/96x65) h=15 h=13 w(10,10,150x60/150x60) "
    "edit(13,13,144x15/144x15) list(10,31,150x30/146x26) dropped(10,10,160,70) show=1 list(10,31,150x30/146x26) "
    "54008041/200,id1000,ours ComboLBox extra=2 class=2056 top=0 visible=1 show=1 list(10,31,150x30/146x26) "
    "54008041/200,id1000,ours ComboLBox extra=2 class=2056 top=0 max=0 page=0 width=-1 list(10,31,150x30/146x26) "
    "setw=0 list(10,31,150x30/146x26) code=129 code=137",
    /* dropdown */
    "w(10,10,100x24/100x24) style=1342177794 ex=0 item(3,3,81,21) button(82,2,98,22) state=0 own=3 "
    "edit(13,13,78x18/78x18) 50000300/0,id1001,ours list(100x66/98x64) 44808041/80,id1000,other's ComboLBox extra=2 "
    "class=2056 top=1 dropped(10,10,110,110) h=18 h=16 width=100 seth=0 w(10,10,100x26/100x26) item(3,3,81,23) "
    "button(82,2,98,24) state=0 own=3 edit(13,13,78x20/78x20) list(100x66/98x64) seth=0 list(100x66/98x64) "
    "dropped(10,10,110,112) w(10,10,100x21/100x21) item(3,3,81,18) button(82,2,98,19) state=0 own=3 "
    "edit(13,13,78x15/78x15) list(100x67/98x65) h=15 h=13 w(10,10,150x21/150x21) edit(13,13,128x15/128x15) "
    "list(150x28/148x26) dropped(10,10,160,70) show=1 list(10,31,150x28/148x26) 54808041/88,id1000,other's ComboLBox "
    "extra=2 class=2056 top=1 visible=1 show=1 list(10,31,150x28/148x26) 54808041/88,id1000,other's ComboLBox "
    "extra=2 class=2056 top=1 max=0 page=0 width=222 list(10,31,222x28/220x26) setw=0 list(10,31,222x28/220x26) "
    "code=129 code=137",
    /* dropdownlist */
    "w(10,10,100x24/100x24) style=1342177795 ex=0 item(3,3,81,21) button(82,2,98,22) state=0 own=0 "
    "list(100x66/98x64) 44808041/80,id1000,other's ComboLBox extra=2 class=2056 top=1 dropped(10,10,110,110) h=18 "
    "h=16 width=100 seth=0 w(10,10,100x26/100x26) item(3,3,81,23) button(82,2,98,24) state=0 own=0 "
    "list(100x66/98x64) seth=0 list(100x66/98x64) dropped(10,10,110,112) w(10,10,100x21/100x21) item(3,3,81,18) "
    "button(82,2,98,19) state=0 own=0 list(100x67/98x65) h=15 h=13 w(10,10,150x21/150x21) list(150x28/148x26) "
    "dropped(10,10,160,70) show=1 list(10,31,150x28/148x26) 54808041/88,id1000,other's ComboLBox extra=2 class=2056 "
    "top=1 visible=1 show=1 list(10,31,150x28/148x26) 54808041/88,id1000,other's ComboLBox extra=2 class=2056 top=1 "
    "max=0 page=0 width=222 list(10,31,222x28/220x26) setw=0 list(10,31,222x28/220x26) code=129",
    /* drop-down list */
    "bar w(10,10,100x24/100x24) item(3,3,81,21) button(82,2,98,22) state=0 own=0 list(100x66/98x64) "
    "44808041/80,id1000,other's ComboLBox extra=2 class=2056 top=1 empty(10,34,100x66/98x64) two(10,34,100x34/98x32) "
    "54808041/88,id1000,other's ComboLBox extra=2 class=2056 top=1 more(10,34,100x34/82x32) many(10,34,100x66/82x64) "
    "54A08041/88,id1000,other's ComboLBox extra=2 class=2056 top=1 reset(10,34,100x66/98x64) "
    "54808041/88,id1000,other's ComboLBox extra=2 class=2056 top=1",
    /* drop-down list */
    "bar always w(10,10,100x24/100x24) item(3,3,81,21) button(82,2,98,22) state=0 own=0 list(100x66/82x64) "
    "44A09041/80,id1000,other's ComboLBox extra=2 class=2056 top=1 empty(10,34,100x66/82x64) two(10,34,100x34/82x32) "
    "54A09041/88,id1000,other's ComboLBox extra=2 class=2056 top=1 more(10,34,100x34/82x32) many(10,34,100x66/82x64) "
    "54A09041/88,id1000,other's ComboLBox extra=2 class=2056 top=1 reset(10,34,100x66/82x64) "
    "54A09041/88,id1000,other's ComboLBox extra=2 class=2056 top=1",
    /* drop-down list */
    "no integral w(10,10,100x24/100x24) item(3,3,81,21) button(82,2,98,22) state=0 own=0 list(100x76/98x74) "
    "44808141/80,id1000,other's ComboLBox extra=2 class=2056 top=1 empty(10,34,100x76/98x74) two(10,34,100x34/98x32) "
    "54808141/88,id1000,other's ComboLBox extra=2 class=2056 top=1 more(10,34,100x34/98x32) many(10,34,100x76/98x74) "
    "54808141/88,id1000,other's ComboLBox extra=2 class=2056 top=1 reset(10,34,100x76/98x74) "
    "54808141/88,id1000,other's ComboLBox extra=2 class=2056 top=1",
    /* drop-down list */
    "low w(10,10,100x24/100x24) item(3,3,81,21) button(82,2,98,22) state=0 own=0 list(100x0/98x0) "
    "44808041/80,id1000,other's ComboLBox extra=2 class=2056 top=1 empty(10,34,100x2/98x0) two(10,34,100x2/98x0) "
    "54808041/88,id1000,other's ComboLBox extra=2 class=2056 top=1 more(10,34,100x2/98x0) many(10,34,100x2/98x0) "
    "54808041/88,id1000,other's ComboLBox extra=2 class=2056 top=1 reset(10,34,100x2/98x0) "
    "54808041/88,id1000,other's ComboLBox extra=2 class=2056 top=1",
    /* drop-down list */
    "one w(10,10,100x24/100x24) item(3,3,81,21) button(82,2,98,22) state=0 own=0 list(100x18/98x16) "
    "44808041/80,id1000,other's ComboLBox extra=2 class=2056 top=1 empty(10,34,100x18/98x16) two(10,34,100x18/98x16) "
    "54808041/88,id1000,other's ComboLBox extra=2 class=2056 top=1 more(10,34,100x18/98x16) many(10,34,100x18/98x16) "
    "54808041/88,id1000,other's ComboLBox extra=2 class=2056 top=1 reset(10,34,100x18/98x16) "
    "54808041/88,id1000,other's ComboLBox extra=2 class=2056 top=1",
    /* above */
    "item(3,3,81,21) button(82,2,98,22) state=0 own=0 list(10,-264,100x274/98x272)",
    /* simple */
    "[-1 '' open 0-0 dad] button SETFOCUS =1 [-1 '' open 0-0 edit] cap=0 / =1 [-1 '' open 0-0 edit] cap=0 move [-1 "
    "'' open 0-0 edit] lb=-1 press [1 '' open 0-0 edit] / SELENDOK SELCHANGE'' [1 'b1' open 0-2 edit] cap=0 again [1 "
    "'b1' open 0-2 edit] same SELENDOK SELCHANGE'b1' [1 'b1' open 0-2 edit] again [1 'b1' open 0-2 edit] outside / "
    "[1 'b1' open 0-2 edit] [1 'b1' open 0-2 edit] drag [1 'b1' open 0-2 edit] lb=1 cap=0 [1 'b1' open 0-2 edit] [1 "
    "'b1' open 0-2 edit] field [1 'b1' open 0-2 edit] field [1 'b1' open 0-2 edit] show [1 'b1' open 0-2 edit] away "
    "KILLFOCUS [1 'b1' open 0-0 dad] back SETFOCUS [1 'b1' open 0-2 edit] away KILLFOCUS [1 'b1' open 0-0 dad] typed "
    "SETFOCUS EDITUPDATE EDITCHANGE [-1 'x' open 1-1 edit] KILLFOCUS",
    /* dropdown */
    "[-1 '' 0-0 dad] button SETFOCUS DROPDOWN =1 [-1 '' open 0-0 edit] cap=1 / =1 [-1 '' open 0-0 edit] cap=2 move "
    "[1 '' open 0-0 edit] lb=1 press [1 '' open 0-0 edit] / SELENDOK CLOSEUP SELCHANGE'' [1 'b1' 0-2 edit] cap=0 "
    "again DROPDOWN [1 'b1' open 0-2 edit] same SELENDOK CLOSEUP SELCHANGE'b1' [2 'c2' 0-2 edit] again DROPDOWN [2 "
    "'c2' open 0-2 edit] outside SELENDCANCEL CLOSEUP / [2 'c2' 0-2 edit] [2 'c2' 0-2 edit] drag DROPDOWN [4 'c2' "
    "open 0-2 edit] lb=4 cap=2 SELENDOK CLOSEUP SELCHANGE'c2' [4 'e4' 0-2 edit] [4 'e4' 0-2 edit] field [4 'e4' 0-2 "
    "edit] field [4 'e4' 0-2 edit] show DROPDOWN [4 'e4' open 0-2 edit] away SELENDCANCEL CLOSEUP KILLFOCUS [4 'e4' "
    "0-0 dad] back SETFOCUS [4 'e4' 0-2 edit] away SELENDCANCEL KILLFOCUS [4 'e4' 0-0 dad] typed SETFOCUS EDITUPDATE "
    "EDITCHANGE [-1 'x' 1-1 edit] SELENDCANCEL KILLFOCUS",
    /* dropdownlist */
    "[-1 '' -1--1 dad] button SETFOCUS DROPDOWN =1 [-1 '' open -1--1 combo] cap=1 / =1 [-1 '' open -1--1 combo] "
    "cap=2 move [1 'b1' open -1--1 combo] lb=1 press [1 'b1' open -1--1 combo] / SELENDOK CLOSEUP SELCHANGE'b1' [1 "
    "'b1' -1--1 combo] cap=0 again DROPDOWN [1 'b1' open -1--1 combo] same SELENDOK CLOSEUP SELCHANGE'c2' [2 'c2' "
    "-1--1 combo] again DROPDOWN [2 'c2' open -1--1 combo] outside SELENDCANCEL CLOSEUP / [2 'c2' -1--1 combo] [2 "
    "'c2' -1--1 combo] drag DROPDOWN [4 'e4' open -1--1 combo] lb=4 cap=2 SELENDOK CLOSEUP SELCHANGE'e4' [4 'e4' "
    "-1--1 combo] [4 'e4' -1--1 combo] field DROPDOWN [4 'e4' open -1--1 combo] field SELENDOK CLOSEUP [4 'e4' -1--1 "
    "combo] show DROPDOWN [4 'e4' open -1--1 combo] away SELENDCANCEL CLOSEUP KILLFOCUS [4 'e4' -1--1 dad] back "
    "SETFOCUS [4 'e4' -1--1 combo] away SELENDCANCEL KILLFOCUS [4 'e4' -1--1 dad]",
    /* simple */
    "ui=-1 ui=0 SETFOCUS [-1 '' open 0-0 edit] down SELENDOK SELCHANGE'' [0 'a0' open 0-2 edit] down SELENDOK "
    "SELCHANGE'a0' [1 'b1' open 0-2 edit] up SELENDOK SELCHANGE'b1' [0 'a0' open 0-2 edit] up [0 'a0' open 0-2 edit] "
    "right [0 'a0' open 2-2 edit] left [0 'a0' open 1-1 edit] next SELENDOK SELCHANGE'a0' [3 'd3' open 0-2 edit] "
    "prior SELENDOK SELCHANGE'd3' [0 'a0' open 0-2 edit] end [0 'a0' open 2-2 edit] home [0 'a0' open 0-0 edit] "
    "return [0 'a0' open 0-0 edit] escape [0 'a0' open 0-0 edit] f4 [0 'a0' open 0-0 edit] code=137 down SELENDOK "
    "SELCHANGE'a0' [1 'b1' open 0-2 edit] next SELENDOK SELCHANGE'b1' [4 'e4' open 0-2 edit] return [4 'e4' open 0-2 "
    "edit] f4 [4 'e4' open 0-2 edit] down SELENDOK SELCHANGE'e4' [5 'f5' open 0-2 edit] escape [5 'f5' open 0-2 "
    "edit] f4 [5 'f5' open 0-2 edit] down SELENDOK SELCHANGE'f5' [6 'g6' open 0-2 edit] f4 [6 'g6' open 0-2 edit] "
    "alt-down [6 'g6' open 0-2 edit] down SELENDOK SELCHANGE'g6' [7 'h7' open 0-2 edit] alt-up [7 'h7' open 0-2 "
    "edit] 'c' EDITUPDATE EDITCHANGE [-1 'c' open 1-1 edit] '?' EDITUPDATE EDITCHANGE [-1 'c?' open 2-2 edit] ' ' "
    "EDITUPDATE EDITCHANGE [-1 'c? ' open 3-3 edit] [-1 'c? ' open 3-3 edit] 'd' EDITUPDATE EDITCHANGE [-1 'c? d' "
    "open 4-4 edit] 13 SELENDOK [-1 'c? d' open 4-4 edit] [-1 'c? d' open 4-4 edit]",
    /* simple */
    "ui=-1 ui=0 SETFOCUS [-1 '' open 0-0 edit] down SELENDOK SELCHANGE'' [0 'a0' open 0-2 edit] down SELENDOK "
    "SELCHANGE'a0' [1 'b1' open 0-2 edit] up SELENDOK SELCHANGE'b1' [0 'a0' open 0-2 edit] up [0 'a0' open 0-2 edit] "
    "right [0 'a0' open 2-2 edit] left [0 'a0' open 1-1 edit] next SELENDOK SELCHANGE'a0' [3 'd3' open 0-2 edit] "
    "prior SELENDOK SELCHANGE'd3' [0 'a0' open 0-2 edit] end [0 'a0' open 2-2 edit] home [0 'a0' open 0-0 edit] "
    "return [0 'a0' open 0-0 edit] escape [0 'a0' open 0-0 edit] f4 [0 'a0' open 0-0 edit] code=137 down SELENDOK "
    "SELCHANGE'a0' [1 'b1' open 0-2 edit] next SELENDOK SELCHANGE'b1' [4 'e4' open 0-2 edit] return [4 'e4' open 0-2 "
    "edit] f4 [4 'e4' open 0-2 edit] down SELENDOK SELCHANGE'e4' [5 'f5' open 0-2 edit] escape [5 'f5' open 0-2 "
    "edit] f4 [5 'f5' open 0-2 edit] down SELENDOK SELCHANGE'f5' [6 'g6' open 0-2 edit] f4 [6 'g6' open 0-2 edit] "
    "alt-down [6 'g6' open 0-2 edit] down SELENDOK SELCHANGE'g6' [7 'h7' open 0-2 edit] alt-up [7 'h7' open 0-2 "
    "edit] 'c' EDITUPDATE EDITCHANGE [-1 'c' open 1-1 edit] '?' EDITUPDATE EDITCHANGE [-1 'c?' open 2-2 edit] ' ' "
    "EDITUPDATE EDITCHANGE [-1 'c? ' open 3-3 edit] [-1 'c? ' open 3-3 edit] 'd' EDITUPDATE EDITCHANGE [-1 'c? d' "
    "open 4-4 edit] 13 SELENDOK [-1 'c? d' open 4-4 edit] [-1 'c? d' open 4-4 edit]",
    /* dropdown */
    "ui=0 ui=0 SETFOCUS [-1 '' 0-0 edit] down SELENDOK SELCHANGE'' [0 'a0' 0-2 edit] down SELENDOK SELCHANGE'a0' [1 "
    "'b1' 0-2 edit] up SELENDOK SELCHANGE'b1' [0 'a0' 0-2 edit] up [0 'a0' 0-2 edit] right [0 'a0' 2-2 edit] left [0 "
    "'a0' 1-1 edit] next SELENDOK SELCHANGE'a0' [3 'd3' 0-2 edit] prior SELENDOK SELCHANGE'd3' [0 'a0' 0-2 edit] end "
    "[0 'a0' 2-2 edit] home [0 'a0' 0-0 edit] return [0 'a0' 0-0 edit] escape [0 'a0' 0-0 edit] f4 DROPDOWN [0 'a0' "
    "open 0-2 edit] code=137 down SELCHANGE'a0' [1 'b1' open 0-2 edit] next SELCHANGE'b1' [4 'e4' open 0-2 edit] "
    "return [4 'e4' open 0-2 edit] SELENDCANCEL CLOSEUP f4 DROPDOWN [4 'e4' open 0-2 edit] down SELCHANGE'e4' [5 "
    "'f5' open 0-2 edit] escape [5 'f5' open 0-2 edit] SELENDCANCEL CLOSEUP f4 DROPDOWN [5 'f5' open 0-2 edit] down "
    "SELCHANGE'f5' [6 'g6' open 0-2 edit] f4 SELENDOK CLOSEUP [6 'g6' 0-2 edit] alt-down DROPDOWN [6 'g6' open 0-2 "
    "edit] down SELCHANGE'g6' [7 'h7' open 0-2 edit] alt-up SELENDOK CLOSEUP [7 'h7' 0-2 edit] 'c' EDITUPDATE "
    "EDITCHANGE [-1 'c' 1-1 edit] '?' EDITUPDATE EDITCHANGE [-1 'c?' 2-2 edit] ' ' EDITUPDATE EDITCHANGE [-1 'c? ' "
    "3-3 edit] DROPDOWN [-1 'c? ' open 3-3 edit] 'd' EDITUPDATE EDITCHANGE [-1 'c? d' open 4-4 edit] 13 SELENDOK "
    "CLOSEUP [-1 'c? d' 4-4 edit] [-1 'c? d' 4-4 edit]",
    /* dropdown */
    "ui=0 ui=1 SETFOCUS [-1 '' 0-0 edit] down DROPDOWN [-1 '' open 0-0 edit] down SELCHANGE'' [0 'a0' open 0-2 edit] "
    "up [0 'a0' open 0-2 edit] up [0 'a0' open 0-2 edit] right [0 'a0' open 2-2 edit] left [0 'a0' open 1-1 edit] "
    "next SELCHANGE'a0' [3 'd3' open 0-2 edit] prior SELCHANGE'd3' [0 'a0' open 0-2 edit] end [0 'a0' open 2-2 edit] "
    "home [0 'a0' open 0-0 edit] return [0 'a0' open 0-0 edit] escape [0 'a0' open 0-0 edit] f4 [0 'a0' open 0-0 "
    "edit] code=137 down SELCHANGE'a0' [1 'b1' open 0-2 edit] next SELCHANGE'b1' [4 'e4' open 0-2 edit] return [4 "
    "'e4' open 0-2 edit] SELENDCANCEL CLOSEUP f4 [4 'e4' 0-2 edit] down DROPDOWN [4 'e4' open 0-2 edit] escape [4 "
    "'e4' open 0-2 edit] SELENDCANCEL CLOSEUP f4 [4 'e4' 0-2 edit] down DROPDOWN [4 'e4' open 0-2 edit] f4 [4 'e4' "
    "open 0-2 edit] SELENDCANCEL CLOSEUP alt-down DROPDOWN [4 'e4' open 0-2 edit] down SELCHANGE'e4' [5 'f5' open "
    "0-2 edit] alt-up SELENDCANCEL CLOSEUP [5 'f5' 0-2 edit] 'c' EDITUPDATE EDITCHANGE [-1 'c' 1-1 edit] '?' "
    "EDITUPDATE EDITCHANGE [-1 'c?' 2-2 edit] ' ' EDITUPDATE EDITCHANGE [-1 'c? ' 3-3 edit] DROPDOWN [-1 'c? ' open "
    "3-3 edit] 'd' EDITUPDATE EDITCHANGE [-1 'c? d' open 4-4 edit] 13 SELENDOK CLOSEUP [-1 'c? d' 4-4 edit] [-1 'c? "
    "d' 4-4 edit]",
    /* dropdownlist */
    "ui=0 ui=0 SETFOCUS [-1 '' -1--1 combo] down SELENDOK SELCHANGE'a0' [0 'a0' -1--1 combo] down SELENDOK "
    "SELCHANGE'b1' [1 'b1' -1--1 combo] up SELENDOK SELCHANGE'a0' [0 'a0' -1--1 combo] up [0 'a0' -1--1 combo] right "
    "SELENDOK SELCHANGE'b1' [1 'b1' -1--1 combo] left SELENDOK SELCHANGE'a0' [0 'a0' -1--1 combo] next SELENDOK "
    "SELCHANGE'd3' [3 'd3' -1--1 combo] prior SELENDOK SELCHANGE'a0' [0 'a0' -1--1 combo] end SELENDOK "
    "SELCHANGE'l11' [11 'l11' -1--1 combo] home SELENDOK SELCHANGE'a0' [0 'a0' -1--1 combo] return [0 'a0' -1--1 "
    "combo] escape [0 'a0' -1--1 combo] f4 DROPDOWN [0 'a0' open -1--1 combo] code=129 down SELCHANGE'b1' [1 'b1' "
    "open -1--1 combo] next SELCHANGE'e4' [4 'e4' open -1--1 combo] return SELENDOK CLOSEUP [4 'e4' -1--1 combo] f4 "
    "DROPDOWN [4 'e4' open -1--1 combo] down SELCHANGE'f5' [5 'f5' open -1--1 combo] escape SELENDCANCEL CLOSEUP [5 "
    "'f5' -1--1 combo] f4 DROPDOWN [5 'f5' open -1--1 combo] down SELCHANGE'g6' [6 'g6' open -1--1 combo] f4 "
    "SELENDOK CLOSEUP [6 'g6' -1--1 combo] alt-down DROPDOWN [6 'g6' open -1--1 combo] down SELCHANGE'h7' [7 'h7' "
    "open -1--1 combo] alt-up SELENDOK CLOSEUP [7 'h7' -1--1 combo] 'c' SELENDOK SELCHANGE'c2' [2 'c2' -1--1 combo] "
    "'?' [2 'c2' -1--1 combo] ' ' [2 'c2' -1--1 combo] DROPDOWN [2 'c2' open -1--1 combo] 'd' SELCHANGE'd3' [3 'd3' "
    "open -1--1 combo] 13 [3 'd3' open -1--1 combo] SELENDCANCEL CLOSEUP [3 'd3' -1--1 combo]",
    /* dropdownlist */
    "ui=0 ui=1 SETFOCUS [-1 '' -1--1 combo] down DROPDOWN [-1 '' open -1--1 combo] down SELCHANGE'a0' [0 'a0' open "
    "-1--1 combo] up [0 'a0' open -1--1 combo] up [0 'a0' open -1--1 combo] right SELCHANGE'b1' [1 'b1' open -1--1 "
    "combo] left SELCHANGE'a0' [0 'a0' open -1--1 combo] next SELCHANGE'd3' [3 'd3' open -1--1 combo] prior "
    "SELCHANGE'a0' [0 'a0' open -1--1 combo] end SELCHANGE'l11' [11 'l11' open -1--1 combo] home SELCHANGE'a0' [0 "
    "'a0' open -1--1 combo] return SELENDOK CLOSEUP [0 'a0' -1--1 combo] escape [0 'a0' -1--1 combo] f4 [0 'a0' "
    "-1--1 combo] code=129 down DROPDOWN [0 'a0' open -1--1 combo] next SELCHANGE'd3' [3 'd3' open -1--1 combo] "
    "return SELENDOK CLOSEUP [3 'd3' -1--1 combo] f4 [3 'd3' -1--1 combo] down DROPDOWN [3 'd3' open -1--1 combo] "
    "escape SELENDCANCEL CLOSEUP [3 'd3' -1--1 combo] f4 [3 'd3' -1--1 combo] down DROPDOWN [3 'd3' open -1--1 "
    "combo] f4 [3 'd3' open -1--1 combo] SELENDCANCEL CLOSEUP alt-down DROPDOWN [3 'd3' open -1--1 combo] down "
    "SELCHANGE'e4' [4 'e4' open -1--1 combo] alt-up SELENDOK CLOSEUP [4 'e4' -1--1 combo] 'c' SELENDOK SELCHANGE'c2' "
    "[2 'c2' -1--1 combo] '?' [2 'c2' -1--1 combo] ' ' [2 'c2' -1--1 combo] DROPDOWN [2 'c2' open -1--1 combo] 'd' "
    "SELCHANGE'd3' [3 'd3' open -1--1 combo] 13 [3 'd3' open -1--1 combo] SELENDCANCEL CLOSEUP [3 'd3' -1--1 combo]",
    /* simple */
    "[-1 '' open 0-0 dad] cur=-1 add=0 add=1 add=2 ins=1 ins=-1 [-1 '' open 0-0 dad] cur=1 [1 '[in]' open 0-0 dad] "
    "cur=-1 [1 '[in]' open 0-0 dad] cur=2 cur=-1 [-1 '' open 0-0 dad] select=2 [2 'abcd' open 0-0 dad] select=-1 [2 "
    "'abcd' open 0-0 dad] find=2 find=1 find=-1 settext=1 [2 'xyz' open 0-0 dad] settext=1 [2 'none' open 0-0 dad] "
    "settext=1 [2 '' open 0-0 dad] cur=0 editsel=1 [0 'abc' open 1-2 dad] editsel=1 [0 'abc' open 2-2 dad] editsel=1 "
    "[0 'abc' open 0-3 dad] len=3 len=-1 text=4 [in] text=-1 data=1 data=5 data=-1 data=-1 top=0 top=0 top=-1 "
    "limit=1 storage=32 extent=0 extent=200 locale=1 locale=-1 width=-1 h=0 h=-1 h=-1 h=-1 h=16 delete(3,2,0,5) "
    "del=3 [-1 '' open 0-0 dad] del=-1 cur=1 del=2 [1 'abcd' open 0-0 dad] count=2 reset=1 [-1 '' open 0-0 dad] "
    "gettext=0 gettext=0 ui=-1 copy=0 gettext=3 abc",
    /* dropdown */
    "[-1 '' 0-0 dad] cur=-1 add=0 add=1 add=2 ins=1 ins=-1 [-1 '' 0-0 dad] cur=1 [1 '[in]' 0-0 dad] cur=-1 [1 '[in]' "
    "0-0 dad] cur=2 cur=-1 [-1 '' 0-0 dad] select=2 [2 'abcd' 0-0 dad] select=-1 [2 'abcd' 0-0 dad] find=2 find=1 "
    "find=-1 settext=1 [2 'xyz' 0-0 dad] settext=1 [2 'none' 0-0 dad] settext=1 [2 '' 0-0 dad] cur=0 editsel=1 [0 "
    "'abc' 1-2 dad] editsel=1 [0 'abc' 2-2 dad] editsel=1 [0 'abc' 0-3 dad] len=3 len=-1 text=4 [in] text=-1 data=1 "
    "data=5 data=-1 data=-1 top=0 top=0 top=-1 limit=1 storage=32 extent=0 extent=200 locale=1 locale=-1 width=100 "
    "h=0 h=-1 h=-1 h=-1 h=16 delete(3,2,0,5) del=3 [-1 '' 0-0 dad] del=-1 cur=1 del=2 [1 'abcd' 0-0 dad] count=2 "
    "reset=1 [-1 '' 0-0 dad] gettext=0 gettext=0 ui=-1 copy=0 gettext=3 abc",
    /* dropdownlist */
    "[-1 '' -1--1 dad] cur=-1 add=0 add=1 add=2 ins=1 ins=-1 [-1 '' -1--1 dad] cur=1 [1 '[in]' -1--1 dad] cur=-1 [1 "
    "'[in]' -1--1 dad] cur=2 cur=-1 [-1 '' -1--1 dad] select=2 [2 'abcd' -1--1 dad] select=-1 [2 'abcd' -1--1 dad] "
    "find=2 find=1 find=-1 settext=-1 [2 'abcd' -1--1 dad] settext=-1 [2 'abcd' -1--1 dad] settext=-1 [2 'abcd' "
    "-1--1 dad] cur=0 editsel=-1 [0 'abc' -1--1 dad] editsel=-1 [0 'abc' -1--1 dad] editsel=-1 [0 'abc' -1--1 dad] "
    "len=3 len=-1 text=4 [in] text=-1 data=1 data=5 data=-1 data=-1 top=0 top=0 top=-1 limit=-1 storage=32 extent=0 "
    "extent=200 locale=1 locale=-1 width=100 h=0 h=-1 h=-1 h=-1 h=16 delete(3,2,0,5) del=3 [-1 '' -1--1 dad] del=-1 "
    "cur=1 del=2 [1 'abcd' -1--1 dad] count=2 reset=1 [-1 '' -1--1 dad] gettext=0 gettext=0 ui=-1 copy=-1 gettext=4 "
    "abc",
    /* dropdown */
    "SETFOCUS hover DROPDOWN top=1 [3 'b1' open 0-2 edit] hide SELENDCANCEL SELENDOK CLOSEUP SELCHANGE'b1' [1 'b1' "
    "0-2 edit] hover DROPDOWN top=1 [3 'b1' open 0-2 edit] f4 SELENDOK SELENDOK CLOSEUP SELCHANGE'b1' [3 'd3' 0-2 "
    "edit] hover DROPDOWN top=3 [5 'd3' open 0-2 edit] outside SELENDCANCEL SELENDOK CLOSEUP SELCHANGE'd3' [3 'd3' "
    "0-2 edit] hover DROPDOWN top=3 [5 'd3' open 0-2 edit] dad SELENDCANCEL SELENDOK CLOSEUP SELCHANGE'd3' KILLFOCUS "
    "[3 'd3' 0-0 dad] SETFOCUS DROPDOWN top=4 SELENDCANCEL CLOSEUP [3 'd3' 0-2 edit] DROPDOWN top=3 [5 'f5' open 0-2 "
    "edit] SELENDCANCEL SELENDOK CLOSEUP SELCHANGE'f5'",
    /* dropdownlist */
    "SETFOCUS hover DROPDOWN top=1 [3 'd3' open -1--1 combo] hide SELENDCANCEL SELENDOK CLOSEUP SELCHANGE'b1' [1 "
    "'b1' -1--1 combo] hover DROPDOWN top=1 [3 'd3' open -1--1 combo] f4 SELENDOK SELENDOK CLOSEUP SELCHANGE'd3' [3 "
    "'d3' -1--1 combo] hover DROPDOWN top=3 [5 'f5' open -1--1 combo] outside SELENDCANCEL SELENDOK CLOSEUP "
    "SELCHANGE'd3' [3 'd3' -1--1 combo] hover DROPDOWN top=3 [5 'f5' open -1--1 combo] dad SELENDCANCEL SELENDOK "
    "CLOSEUP SELCHANGE'd3' KILLFOCUS [3 'd3' -1--1 dad] SETFOCUS DROPDOWN top=4 SELENDCANCEL CLOSEUP [3 'd3' -1--1 "
    "combo] DROPDOWN top=3 [5 'f5' open -1--1 combo] SELENDCANCEL SELENDOK CLOSEUP SELCHANGE'd3'",
    /* text and list */
    "SETFOCUS EDITUPDATE EDITCHANGE [-1 'c' 1-1 edit] DROPDOWN [2 'c2' open 0-2 edit] SELENDCANCEL CLOSEUP [2 'c2' "
    "0-2 edit] [2 'E4' 0-0 edit] DROPDOWN [4 'e4' open 0-2 edit] down SELCHANGE'e4' [5 'f5' open 0-2 edit] "
    "SELENDCANCEL CLOSEUP [5 'f5' 0-2 edit] down SELENDOK SELCHANGE'zz' [6 'g6' 0-2 edit] DROPDOWN [3 'd3' open 0-2 "
    "edit] SELENDCANCEL CLOSEUP [3 'd3' 0-2 edit] DROPDOWN [3 'd3' open 0-2 edit] SELENDOK CLOSEUP [3 'd3' 0-2 edit] "
    "cur=-1 [3 'd3' 0-2 edit] [-1 '' 0-0 edit] up SELENDOK SELCHANGE'' [3 'd3' 0-2 edit]",
    /* a field height of its own */
    "h=0 w(10,10,100x104/100x104) w(10,10,120x90/120x90) h=18 w(10,10,120x36/120x36) h=0 w(10,10,120x18/120x18) h=18 "
    "w(10,10,120x14/120x14) h=18 w(10,10,120x90/120x90) h=18 w(10,10,130x90/130x90) h=18 dropped(10,10,140,100)",
    /* a field height of its own */
    "h=0 w(10,10,100x36/100x36) w(10,10,120x24/120x24) h=18 w(10,10,120x24/120x24) h=0 w(10,10,120x14/120x14) h=8 "
    "w(10,10,120x14/120x14) h=8 w(10,10,120x24/120x24) h=18 w(10,10,130x24/130x24) h=18 dropped(10,10,140,100)",
    /* a field height of its own */
    "h=0 w(10,10,100x36/100x36) w(10,10,120x24/120x24) h=18 w(10,10,120x24/120x24) h=0 w(10,10,120x14/120x14) h=8 "
    "w(10,10,120x14/120x14) h=8 w(10,10,120x24/120x24) h=18 w(10,10,130x24/130x24) h=18 dropped(10,10,140,100)",
    /* fixed list */
    "measure(3,2,-1,h18) measure(3,2,0,h16) w(10,10,100x26/100x26) item(3,3,81,23) button(82,2,98,24) state=0 own=0 "
    "list(100x62/98x60) h=20 h=20 | cur draw(3,1,a1,s1000,3-81,3-23) ; | focus draw(3,1,a1,s1011,3-81,3-23) SETFOCUS "
    "; | drop DROPDOWN draw(3,1,a1,s1000,3-81,3-23) ; draw(3,1,a4,s1,0-98,20-40) draw(3,0,a1,s0,0-98,0-20) "
    "draw(3,1,a1,s1,0-98,20-40) draw(3,2,a1,s0,0-98,40-60) draw(3,1,a4,s11,0-98,20-40) | down "
    "draw(3,1,a4,s1,0-98,20-40) draw(3,2,a4,s10,0-98,40-60) draw(3,2,a4,s0,0-98,40-60) draw(3,1,a2,s0,0-98,20-40) "
    "draw(3,2,a2,s1,0-98,40-60) draw(3,2,a4,s11,0-98,40-60) SELCHANGE'\003' draw(3,2,a1,s1000,3-81,3-23) ; | close "
    "SELENDCANCEL CLOSEUP ; | kill SELENDCANCEL draw(3,2,a1,s1000,3-81,3-23) KILLFOCUS ; | disable ; "
    "draw(3,2,a1,s1004,3-81,3-23) | delete =2 ; draw(3,1,a1,s1000,3-81,3-23) destroy delete(3,2,1,3) delete(3,2,0,1)",
    /* variable list */
    "measure(3,2,-1,h18) w(10,10,100x26/100x26) item(3,3,81,23) button(82,2,98,24) state=0 own=0 list(100x74/98x72) "
    "h=20 h=16 measure(3,2,0,h16,1) measure(3,2,1,h16,0) measure(3,2,2,h16,3) | cur draw(3,1,a1,s1000,3-81,3-23) ; | "
    "focus draw(3,1,a1,s1011,3-81,3-23) SETFOCUS ; | drop DROPDOWN draw(3,1,a1,s1000,3-81,3-23) ; "
    "draw(3,1,a4,s1,0-98,20-41) draw(3,0,a1,s0,0-98,0-20) draw(3,1,a1,s1,0-98,20-41) draw(3,2,a1,s0,0-98,41-63) "
    "draw(3,1,a4,s11,0-98,20-41) | down draw(3,1,a4,s1,0-98,20-41) draw(3,2,a4,s10,0-98,41-63) "
    "draw(3,2,a4,s0,0-98,41-63) draw(3,1,a2,s0,0-98,20-41) draw(3,2,a2,s1,0-98,41-63) draw(3,2,a1,s1,0-98,21-43) "
    "draw(3,2,a4,s11,0-98,21-43) SELCHANGE'\003' draw(3,2,a1,s1000,3-81,3-23) ; | close SELENDCANCEL CLOSEUP ; | "
    "kill SELENDCANCEL draw(3,2,a1,s1000,3-81,3-23) KILLFOCUS ; | disable ; draw(3,2,a1,s1004,3-81,3-23) | delete =2 "
    "; draw(3,1,a1,s1000,3-81,3-23) destroy delete(3,2,1,3) delete(3,2,0,1)",
    /* fixed */
    "measure(3,2,-1,h18) measure(3,2,0,h16) w(10,10,100x26/100x26) item(3,3,81,23) button(82,2,98,24) state=0 own=3 "
    "edit(13,13,78x20/78x20) list(100x62/98x60) h=20 h=20 | cur ; | focus SETFOCUS ; | drop DROPDOWN ; "
    "draw(3,0,a1,s0,0-98,0-20) draw(3,1,a1,s0,0-98,20-40) draw(3,2,a1,s0,0-98,40-60) | down "
    "draw(3,0,a2,s1,0-98,0-20) SELCHANGE'' ; | close SELENDCANCEL CLOSEUP ; | kill SELENDCANCEL KILLFOCUS ; | "
    "disable ; | delete =2 ; destroy delete(3,2,1,3) delete(3,2,0,1)",
    /* fixed simple */
    "measure(3,2,-1,h18) measure(3,2,0,h16) w(10,10,100x100/100x100) item(3,3,97,23) button(0,0,0,0) state=32768 "
    "own=3 edit(13,13,94x20/94x20) list(10,36,100x64/96x60) h=20 h=20 | cur draw(3,1,a2,s1,0-96,20-40) ; | focus "
    "SETFOCUS ; | drop ; | down draw(3,1,a2,s0,0-96,20-40) draw(3,2,a2,s1,0-96,40-60) SELENDOK SELCHANGE'' ; | close "
    "; | kill KILLFOCUS ; | disable ; draw(3,0,a1,s4,0-96,0-20) draw(3,1,a1,s4,0-96,20-40) "
    "draw(3,2,a1,s5,0-96,40-60) | delete =2 ; draw(3,0,a1,s0,0-96,0-20) draw(3,1,a1,s1,0-96,20-40) destroy "
    "delete(3,2,1,3) delete(3,2,0,1)",
    /* fixed list with strings */
    "measure(3,2,-1,h18) measure(3,2,0,h16) w(10,10,100x26/100x26) item(3,3,81,23) button(82,2,98,24) state=0 own=0 "
    "list(100x62/98x60) h=20 h=20 | cur draw(3,1,a1,s1000,3-81,3-23) ; | focus draw(3,1,a1,s1011,3-81,3-23) SETFOCUS "
    "; | drop DROPDOWN draw(3,1,a1,s1000,3-81,3-23) ; draw(3,1,a4,s1,0-98,20-40) draw(3,0,a1,s0,0-98,0-20) "
    "draw(3,1,a1,s1,0-98,20-40) draw(3,2,a1,s0,0-98,40-60) draw(3,1,a4,s11,0-98,20-40) | down "
    "draw(3,1,a4,s1,0-98,20-40) draw(3,2,a4,s10,0-98,40-60) draw(3,2,a4,s0,0-98,40-60) draw(3,1,a2,s0,0-98,20-40) "
    "draw(3,2,a2,s1,0-98,40-60) draw(3,2,a4,s11,0-98,40-60) SELCHANGE'one' draw(3,2,a1,s1000,3-81,3-23) ; | close "
    "SELENDCANCEL CLOSEUP ; | kill SELENDCANCEL draw(3,2,a1,s1000,3-81,3-23) KILLFOCUS ; | disable ; "
    "draw(3,2,a1,s1004,3-81,3-23) | delete =2 ; draw(3,1,a1,s1000,3-81,3-23) destroy",
    /* sorted */
    "measure(3,2,-1,h18) measure(3,2,0,h16) w(10,10,100x26/100x26) item(3,3,81,23) button(82,2,98,24) state=0 own=0 "
    "list(100x62/98x60) h=20 h=20 compare(3,0:1,-1:0) compare(3,0:0,-1:3) compare(3,1:1,-1:3) | cur "
    "draw(3,1,a1,s1000,3-81,3-23) ; | focus draw(3,1,a1,s1011,3-81,3-23) SETFOCUS ; | drop DROPDOWN "
    "draw(3,1,a1,s1000,3-81,3-23) ; draw(3,1,a4,s1,0-98,20-40) draw(3,0,a1,s0,0-98,0-20) draw(3,1,a1,s1,0-98,20-40) "
    "draw(3,2,a1,s0,0-98,40-60) draw(3,1,a4,s11,0-98,20-40) | down draw(3,1,a4,s1,0-98,20-40) "
    "draw(3,2,a4,s10,0-98,40-60) draw(3,2,a4,s0,0-98,40-60) draw(3,1,a2,s0,0-98,20-40) draw(3,2,a2,s1,0-98,40-60) "
    "draw(3,2,a4,s11,0-98,40-60) SELCHANGE'\003' draw(3,2,a1,s1000,3-81,3-23) ; | close SELENDCANCEL CLOSEUP ; | "
    "kill SELENDCANCEL draw(3,2,a1,s1000,3-81,3-23) KILLFOCUS ; | disable ; draw(3,2,a1,s1004,3-81,3-23) | delete "
    "delete(3,2,1,1) =2 ; draw(3,1,a1,s1000,3-81,3-23) destroy delete(3,2,1,3)",
    /* ranges, multiple */
    "3,3=0 ............ 0,0=0 ............ 11,11=0 ............ 3,4=0 ...##....... 4,3=0 ............ 2,99=0 "
    "..########## 99,2=0 ............ 12,12=0 ............ -1,-1=-1 ............ -1,3=-1 ............ 3,-1=-1 "
    "............ 12,99=0 ............",
    /* ranges, extended */
    "3,3=0 ............ 0,0=0 ............ 11,11=0 ............ 3,4=0 ...##....... 4,3=0 ............ 2,99=0 "
    "..########## 99,2=0 ............ 12,12=0 ............ -1,-1=-1 ............ -1,3=-1 ............ 3,-1=-1 "
    "............ 12,99=0 ............",
    /* ranges, multiple */
    "3,3=0 ###.######## 0,0=0 .########### 11,11=0 ###########. 3,4=0 ############ 4,3=0 ###..####### 2,99=0 "
    "############ 99,2=0 ##.......... 12,12=0 ############ -1,-1=-1 ############ -1,3=-1 ############ 3,-1=-1 "
    "############ 12,99=0 ############",
    /* ranges, extended */
    "3,3=0 ###.######## 0,0=0 .########### 11,11=0 ###########. 3,4=0 ############ 4,3=0 ###..####### 2,99=0 "
    "############ 99,2=0 ##.......... 12,12=0 ############ -1,-1=-1 ############ -1,3=-1 ############ 3,-1=-1 "
    "############ 12,99=0 ############",
    /* list track point and reset */
    "track=2 x=7 y=37 captured=0 sel=2 reset=1 empty=0 track=2 x=7 y=37 captured=0 sel=2 reset=1 empty=0",
};
