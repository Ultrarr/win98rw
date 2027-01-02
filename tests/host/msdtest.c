/* SPDX-License-Identifier: GPL-2.0-or-later */
/* SYNCHRONIZE CACHE to USB disks (kernel/usbmsd.c) of the kinds no
 * emulator has: those that do not know the command, refuse it, break off
 * or say nothing, and those whose medium fails; and removable disks that
 * may have been changed. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define KERNEL_H
#define TYPES_H
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
#define MUST_USE __attribute__((warn_unused_result))
#define PACKED __attribute__((packed))
#define V2P(p) ((u32)(uintptr_t)(p))
#include "../../kernel/kfs.h"
#include "../../kernel/usb.h"
/* without kernel/usbgate.c in front of them */
#define usbmsd_changed_ usbmsd_changed
#define usbmsd_flush_ usbmsd_flush
#define usbmsd_name_ usbmsd_name
#define usbmsd_quiet_ usbmsd_quiet
#define usbmsd_ready_ usbmsd_ready
#define usbmsd_removable_ usbmsd_removable
#define usbmsd_rw_ usbmsd_rw
#define usbmsd_sectors_ usbmsd_sectors
#define usbmsd_seen_ usbmsd_seen

static u32 now = 5000;
static u32 vtd_ms(void) { return now; }
static void *heap_alloc(u32 n, int zero) { (void)zero; return calloc(1, n); }
static void heap_free(void *p) { free(p); }
static void kprintf(const char *f, ...) { (void)f; }
void kfs_disk_added(u32 dev) { (void)dev; }
void kfs_disk_gone(u32 dev) { (void)dev; }
int kfs_disk_busy(u32 dev) { (void)dev; return 0; }

/* the device: what it answers to SYNCHRONIZE CACHE, or to another command */
enum { GOOD, SENSE, SILENT, STALLS_CSW, BAD_CSW } how;
static u32 how_often, key, asc;     /* SENSE: key and code; the answer holds how_often times, then GOOD */
static u32 syncs, resets;
static u8 at = 0x35;
static u8 cbw[31], pending_key, pending_asc;
static int stage, data_in;          /* 0 a CBW comes, 1 data, 2 the CSW */

int usb_control(struct usb_dev *d, u8 rt, u8 req, u16 val, u16 idx, u16 len, void *buf)
{
    (void)d; (void)rt; (void)val; (void)idx; (void)len; (void)buf;
    if (req == 0xFF) {
        resets++;
        stage = 0;
    }
    return 0;
}
int usb_clear_halt(struct usb_dev *d, u8 ep) { (void)d; (void)ep; return 0; }
void usb_delay(u32 ms) { now += ms; }
const u8 *usb_next_desc(const u8 *p, const u8 *end, u8 type) { (void)p; (void)end; (void)type; return NULL; }

int usb_bulk(struct usb_dev *d, u8 ep, void *buf, u32 len, u32 ms)
{
    (void)d;
    if (!stage) {
        assert(ep == 2 && len == 31);
        memcpy(cbw, buf, 31);
        memcpy(&data_in, cbw + 8, 4);
        stage = data_in ? 1 : 2;
        return 31;
    }
    if (stage == 1) {
        if (cbw[15] == 0x03) {      /* REQUEST SENSE */
            memset(buf, 0, len);
            ((u8 *)buf)[2] = pending_key;
            ((u8 *)buf)[12] = pending_asc;
        }
        stage = 2;
        return (int)len;
    }
    assert(ep == 0x81 && len == 13);
    u8 csw[13] = { 'U', 'S', 'B', 'S' };
    memcpy(csw + 4, cbw + 4, 4);
    stage = 0;
    if (cbw[15] == 0x35) {
        for (u32 i = 1; i < 10; i++)
            assert(!cbw[15 + i]);   /* the whole medium, not IMMED */
        syncs++;
    }
    if (cbw[15] == at) {
        if (how != GOOD && how_often) {
            how_often--;
            if (how == SILENT) {
                now += ms;
                return USB_TIMEOUT;
            }
            if (how == STALLS_CSW) {
                stage = 2;
                if (!how_often)
                    how_often = 1;
                return USB_STALL;
            }
            if (how == BAD_CSW)
                csw[0] = 0;
            else {
                csw[12] = 1;
                pending_key = (u8)key;
                pending_asc = (u8)asc;
            }
        }
    }
    memcpy(buf, csw, 13);
    return 13;
}

#include "../../kernel/usbmsd.c"

static struct usb_dev dev;
static struct msd msd = { .d = &dev, .ep_in = 0x81, .ep_out = 2, .nluns = 1 };

static void device(int kind, u32 times, u32 k, u32 a)
{
    memset(udisks, 0, sizeof udisks);
    udisks[0].m = &msd;
    udisks[0].used = 1;
    udisks[0].sectors = 1000;
    how = kind;
    how_often = times;
    key = k;
    asc = a;
    syncs = resets = 0;
    stage = 0;
}

static void answer(int kind, u32 times, u32 k, u32 a)
{
    how = kind;
    how_often = times;
    key = k;
    asc = a;
    syncs = 0;
}

int main(void)
{
    static u8 data[512];
    /* knows it */
    device(GOOD, 0, 0, 0);
    assert(!usbmsd_flush(0) && syncs == 1 && !usbmsd_flush(0) && syncs == 2);
    /* a medium or hardware error is told, the first time too, and asked again */
    for (u32 k = 3; k <= 4; k++) {
        device(SENSE, 2, k, 0x0C);
        assert(usbmsd_flush(0) && usbmsd_flush(0) && !usbmsd_flush(0) && syncs == 3);
    }
    /* refused as illegal: not an error, never sent again */
    device(SENSE, 99, 5, 0x20);
    assert(!usbmsd_flush(0) && !usbmsd_flush(0) && syncs == 1);
    device(SENSE, 99, 5, 0x24);
    assert(!usbmsd_flush(0) && !usbmsd_flush(0) && syncs == 1);
    /* failed without a reason, broken off, silent: the same, after one try */
    device(SENSE, 99, 0, 0);
    assert(!usbmsd_flush(0) && !usbmsd_flush(0) && syncs == 1);
    device(BAD_CSW, 99, 0, 0);
    assert(!usbmsd_flush(0) && !usbmsd_flush(0) && syncs == 1 && resets == 1);
    device(STALLS_CSW, 99, 0, 0);
    assert(!usbmsd_flush(0) && resets == 1);
    device(SILENT, 99, 0, 0);
    u32 t = now;
    assert(!usbmsd_flush(0) && !usbmsd_flush(0) && syncs == 1 && resets == 1 && now - t < 6000);
    /* it writes on afterwards */
    assert(!usbmsd_rw(0, 5, 1, data, 1) && usbmsd_quiet(0) == 0);
    now += 700;
    assert(usbmsd_quiet(0) == 700);
    /* once it went well, breaking off is an error, and a single one is made good */
    device(GOOD, 0, 0, 0);
    assert(!usbmsd_flush(0));
    answer(BAD_CSW, 99, 0, 0);
    assert(usbmsd_flush(0) && syncs == 3);
    answer(BAD_CSW, 1, 0, 0);
    assert(!usbmsd_flush(0) && syncs == 2);
    /* a reset is told once, then the command goes well */
    device(SENSE, 1, 6, 0x29);
    assert(!usbmsd_flush(0) && syncs == 2 && !udisks[0].nosync);
    /* another medium may be in, or none: an error, and nothing more is sent */
    device(SENSE, 99, 6, 0x28);
    assert(usbmsd_flush(0) && usbmsd_flush(0) && syncs == 1 && usbmsd_changed(0));
    device(SENSE, 99, 2, 0x3A);
    assert(usbmsd_flush(0) && usbmsd_flush(0) && syncs == 1 && !usbmsd_sectors(0));
    /* a removable disk: a reset told instead of a change, and an answer that
     * got lost, leave open which medium is in. Nothing more is written until
     * usbmsd_ready has told once that it may be another one. */
    static const struct { int how; u8 key, asc; } open[] = {
        { SENSE, 6, 0x28 }, { SENSE, 6, 0x29 }, { SENSE, 6, 0x3A }, { BAD_CSW, 0, 0 }, { SILENT, 0, 0 } };
    static const u8 cmds[] = { 0x2A, 0x28, 0x35, 0x00 };
    for (u32 c = 0; c < sizeof cmds; c++)
        for (u32 i = 0; i < sizeof open / sizeof *open; i++) {
            device(GOOD, 0, 0, 0);
            udisks[0].rmb = 1;
            assert(!usbmsd_flush(0) && !usbmsd_ready(0));
            at = cmds[c];
            answer(open[i].how, 1, open[i].key, open[i].asc);
            if (cmds[c]) {
                assert(cmds[c] == 0x35 ? usbmsd_flush(0) : usbmsd_rw(0, 5, 1, data, cmds[c] == 0x2A));
                assert(!how_often && usbmsd_changed(0) && usbmsd_rw(0, 5, 1, data, 1) && usbmsd_flush(0));
            }
            assert(usbmsd_ready(0) == 1 && !usbmsd_changed(0) && !usbmsd_ready(0));
        }
    /* one that cannot be taken out goes on after a reset */
    device(GOOD, 0, 0, 0);
    at = 0x2A;
    answer(SENSE, 1, 6, 0x29);
    assert(!usbmsd_rw(0, 5, 1, data, 1) && !usbmsd_changed(0));
    /* no such disk */
    assert(!usbmsd_flush(1) && !usbmsd_flush(USBD_MAX));
    puts("msdtest: PASS");
    return 0;
}
