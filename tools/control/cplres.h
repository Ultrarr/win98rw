/* CONTROL.EXE's string resources (control.rc: English and Russian).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CONTROL_CPLRES_H
#define CONTROL_CPLRES_H

/* the window and the pages (in the order of the page numbers) */
#define S_TITLE 1               /* Control Panel */
#define S_TITLE_PAGE 2          /* Control Panel - %s */
/* the program icon (icons/control-panel.ico) */
#define IDI_CONTROL 1
/* the page buttons' icons */
#define IDI_CPL_DISPLAY 2
#define IDI_CPL_SOUND 3
#define IDI_CPL_MOUSE 4
#define IDI_CPL_DRIVERS 5
#define IDI_CPL_LANGUAGE 6
#define IDI_CPL_JOY 7
#define IDI_CPL_DEVICES 8

#define S_PAGE 10               /* + page: Display, Sound, Mouse, Drivers, Language, Game controllers, win98rw Settings, Device Manager */

#define S_REG_PARTLY 20
#define S_REG_WRITE 21
#define S_APPLY 22
#define S_SAVED 23

#define S_DSP_LABEL 30
#define S_DSP_MODE 31
#define S_DSP_NOW 32
#define S_DSP_CHOOSE 33
#define S_DSP_CHANGED 34
#define S_DSP_NEXT 35
/* the wallpaper and the background colour (the Display page too) */
#define S_WP_LABEL 190
#define S_WP_NONE 191
#define S_WP_BROWSE 192
#define S_WP_CENTER 193
#define S_WP_TILE 194
#define S_WP_STRETCH 195
#define S_WP_COLOR 196
#define S_WP_SAVED 197
#define S_WP_FILTER 198
#define S_WP_HOW 199

#define S_SND_LABEL 40
#define S_SND_NONE 41
#define S_SND_USE 42
#define S_SND_TEST 43
#define S_SND_NOBLASTER 44
#define S_SND_NOTCHOSEN 45
#define S_SND_PLAYING 46
#define S_SND_BEEP 47

#define S_MOU_LEFT 50
#define S_MOU_RIGHT 51
#define S_MOU_SPEED 52
#define S_MOU_SLOW 53
#define S_MOU_MEDIUM 54
#define S_MOU_FAST 55
#define S_MOU_DBLCLICK 56
#define S_MOU_RANGE 57
#define S_MOU_APPLIED 58

#define S_DRV_NOFILE 60
#define S_DRV_NONE 61
#define S_DRV_INSTALLED_DEVS 62
#define S_DRV_INF 63
#define S_DRV_READ 64
#define S_DRV_INSTALL 65
#define S_DRV_CANNOT_READ 66
#define S_DRV_NOID 67
#define S_DRV_MODELS 68
#define S_DRV_NOMODELS 69
#define S_DRV_CHOOSE 70
#define S_DRV_FAILED 71
#define S_DRV_DONE 72
#define S_DRV_MISSING 73
#define S_DRV_FIND 74
#define S_DRV_FOUND 75
#define S_DRV_NOPACK 76
#define S_DRV_HAS 77
#define S_DRV_NOMATCH 78
/* device properties (the Drivers page's Properties button) */
#define S_DRV_PROPS 150
#define S_DRV_GENERAL 151
#define S_DRV_GENTEXT 152
#define S_DRV_RESTART 153
#define S_DRV_PROPS_NONE 154
#define S_DRV_PROPS_SHOWN 155
/* the Device Manager page */
#define S_DM_LABEL 160
#define S_DM_OTHER 161
#define S_DM_NODRIVER 162
#define S_DM_COUNT 163
#define S_DM_REFRESH 164
#define S_DM_PICK 165
#define S_DM_DISABLE 166
#define S_DM_DRIVER 167
#define S_DM_RESOURCES 168
#define S_DM_ST_OK 169
#define S_DM_ST_DISABLED 170
#define S_DM_ST_NONODE 171
#define S_DM_ST_NODRIVER 172
#define S_DM_ST_PROBLEM 173
#define S_DM_RES_NONODE 174
#define S_DM_RES_NONE 175
#define S_DM_RES_HEAD 176
#define S_DM_RES_MEM 177
#define S_DM_RES_IO 178
#define S_DM_RES_DMA 179
#define S_DM_RES_IRQ 180
#define S_DM_DRV_NONE 181
#define S_DM_DRV_TEXT 182
#define S_DM_REMOVE 183
#define S_DM_CONFIRM 184
#define S_DM_REMOVED 185
#define S_DM_REMOVE_FAILED 186
#define S_DM_UPDATE 187
#define S_DM_MISMATCH 188
#define S_DM_PENDING 189

#define S_LNG_UI 80
#define S_LNG_ENGLISH 81
#define S_LNG_RUSSIAN 82
#define S_LNG_SWITCH 83
#define S_LNG_ALTSHIFT 84
#define S_LNG_CTRLSHIFT 85
#define S_LNG_NOKEY 86
#define S_LNG_LAYOUT 87
#define S_LNG_NOTE 88
#define S_LNG_CODEPAGES 89
#define S_LNG_SAVED 90
#define S_LNG_SAVED_CP 91

#define S_JOY_LABEL 100
#define S_JOY_NONE 101
#define S_JOY_RUDDER 102
#define S_JOY_CAL 103
#define S_JOY_NEXT 104
#define S_JOY_STATE 105
#define S_JOY_UNPLUGGED 106
#define S_JOY_NOTSET 107
#define S_JOY_CENTER 108
#define S_JOY_MOVE 109
#define S_JOY_DONE 110
#define S_JOY_SAVED 111
#define S_JOY_NOBUTTON 112
#define S_JOY_TYPE 120          /* + JOY_HW_* - 2: the predefined types */

/* the page win98rw Settings */
#define S_SET_GENERAL 130
#define S_SET_ADVANCED 131
#define S_SET_VALUE 132
#define S_SET_DEFAULT 133       /* the button */
#define S_SET_DEFTAG 134        /* after the default choice */
#define S_SET_NOTSET 135
#define S_SET_BOOT 136
#define S_SET_PROG 137
#define S_SET_RANGE 138
#define S_SET_CHOOSE 139
#define S_SET_ENV 140

/* One block of 4 per switch (tools/control/settings.c cpl_opts): + 0 the
 * name, + 1 the help line, + 2 the choices' labels ('|' between them). A
 * new switch takes the next free block. */
#define S_OPT_DISK 1000
#define S_OPT_IDEDMA 1004
#define S_OPT_VCACHE 1008
#define S_OPT_USB 1012
#define S_OPT_P6EMU 1016
#define S_OPT_DOSRUN 1020
#define S_OPT_IMPORTS 1024
#define S_OPT_SOUND 1028
#define S_OPT_MIDI 1032
#define S_OPT_FM 1036
#define S_OPT_PCSPK 1040
#define S_OPT_AC97 1044
#define S_OPT_WSS 1048
#define S_OPT_DMPORT 1052
#define S_OPT_DMLATENCY 1056
#define S_OPT_ACCEL 1060
#define S_OPT_HWCURSOR 1064
#define S_OPT_OVERLAY 1068
#define S_OPT_DDHAL 1072
#define S_OPT_MODEX 1076
#define S_OPT_D3DHAL 1080
#define S_OPT_D3DTEXMEM 1084
#define S_OPT_VIDEO 1088
#define S_OPT_DISPLAY 1092
#define S_OPT_DRV16 1096
#define S_OPT_IOS 1100
#define S_OPT_NOPNPBIOS 1104
#define S_OPT_DDCPU 1108
#define S_OPT_DSCPU 1112
#define S_OPT_D3DCPU 1116
#define S_OPT_D3DSPAN 1120
#define S_OPT_DDOVERLAY 1124
#define S_OPT_USBCON 1128
#define S_OPT_TRACE 1132
#define S_OPT_APITRACE 1136
#define S_OPT_W16TRACE 1140
#define S_OPT_DDTRACE 1144
#define S_OPT_D3DTRACE 1148
#define S_OPT_NTKTRACE 1156
#define S_OPT_LINKS 1160
#define S_OPT_IFSLOG 1164
#define S_OPT_IOSLOG 1168
#define S_OPT_LFNLOG 1172
#define S_OPT_USBLOG 1176
#define S_OPT_PCSPKTAP 1180
#define S_OPT_TRUETYPE 1184
#define S_OPT_VMDPMI 1188
#define S_OPT_SWAP 1192
#define S_OPT_SWAPSIZE 1196
#define S_OPT_SWAPFILE 1200
#define S_OPT_EMS 1204
#define S_OPT_UMB 1208
#define S_OPT_SNDARB 1212
#define S_OPT_FILEPAGES 1216
#define S_OPT_SWAPGROW 1220
#define S_OPT_VCPI 1224
#define S_OPT_VMDPMIMEM 1228
#define S_OPT_VMXMS 1232
#define S_OPT_LOGFILE 1236
#define S_OPT_DISKWAIT 1240
#define S_OPT_COM 1244
#define S_OPT_COMBAUD 1248
#define S_OPT_COMFLOW 1252
#define S_OPT_COMLOG 1256
#define S_OPT_COMAGENT 1260
#define S_OPT_COMWATCHDOG 1264
#define S_OPT_COMBREAK 1268
#define S_OPT_PANICREBOOT 1272
#define S_OPT_APM 1276
#define S_OPT_DRAGFULL 1280
#define S_OPT_GART 1284
#define S_OPT_REGTRACE 1288
#define S_OPT_VMMTRACE 1292
#define S_OPT_VDSBDA 1296
#define S_OPT_PMAPILOG 1300
#define S_OPT_DPMITRACE 1304
#define S_OPT_IDE32 1308
#define S_OPT_ISAPNP 1312
#define S_OPT_FPS 1316
#define S_OPT_PCCARD 1320
#define S_OPT_FLOPPY 1324

#endif
