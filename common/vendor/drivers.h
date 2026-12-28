/* SPDX-License-Identifier: GPL-2.0-or-later
 * W98RW vendor API function numbers in EAX. */
#ifndef W98RW_VENDOR_DRIVERS_H
#define W98RW_VENDOR_DRIVERS_H

/* Ring 3 drivers and the PC speaker (kernel/kdrv.c, kernel/pcspk.c). */
#define W98RW_KDRV_VERSION             0x400
#define W98RW_CLOCK                    0x401
#define W98RW_LINEAR_TO_PHYS           0x402
#define W98RW_IRQ_CLAIM                0x403
#define W98RW_IRQ_RELEASE              0x404
#define W98RW_IRQ_COUNT                0x405
#define W98RW_SPK_PLAY                 0x406
#define W98RW_SPK_STOP                 0x407
#define W98RW_SPK_STATUS               0x408
#define W98RW_SPK_CONTROL              0x409
#define W98RW_SPK_TONE                 0x40A
#define W98RW_SPK_TAP                  0x40B
#define W98RW_MAP_PHYS                 0x40C
#define W98RW_ALLOC_DMA                0x40D
#define W98RW_UNMAP_PHYS               0x40E

/* Input queue and hardware (kernel/input.c). */
#define W98RW_INPUT_VERSION            0x410
#define W98RW_INPUT_READ               0x411
#define W98RW_INPUT_STATE              0x412
#define W98RW_INPUT_PS2_MOUSE          0x413
#define W98RW_INPUT_GAMEPORT           0x414
#define W98RW_INPUT_CTRL_ALT_DEL       0x415

/* Sound card ownership (kernel/sndarb.c, kernel/kdrv.c). */
#define W98RW_SOUND_TRAP_PORTS         0x418
#define W98RW_SOUND_ACQUIRE            0x419
#define W98RW_SOUND_RELEASE            0x41A
#define W98RW_SOUND_OWNER              0x41B
#define W98RW_DS_PRIMARY               0x41D

/* DirectSound on a registered sound VxD (kernel/dsound.c). */
#define W98RW_DS_OPEN                  0
#define W98RW_DS_POSITION              1
#define W98RW_DS_PAUSE                 2
#define W98RW_DS_RESUME                3
#define W98RW_DS_CLOSE                 4
#define W98RW_DS_FLAGS                 5
#define W98RW_DS_LOCK                  6
#define W98RW_DS_UNLOCK                7
#define W98RW_DS_FORMAT                8
/* its mixing (hardware) sound buffers */
#define W98RW_DS_CAPS                  9
#define W98RW_DS_CAPS_NEEDS            19      /* ECX of CAPS: the driver's DSDDESC_* */
#define W98RW_DS_BUF_NEW               10
#define W98RW_DS_BUF_DUP               11
#define W98RW_DS_BUF_FREE              12
#define W98RW_DS_BUF_PLAY              13
#define W98RW_DS_BUF_STOP              14
#define W98RW_DS_BUF_SETPOS            15
#define W98RW_DS_BUF_POS               16
#define W98RW_DS_BUF_RATE              17
#define W98RW_DS_BUF_VOLUME            18
#define W98RW_DS_BUF_WROTE             19
#define W98RW_DS_BUF_OWNER             20

#endif
