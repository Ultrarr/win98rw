/* SPDX-License-Identifier: GPL-2.0-or-later
 * USB mass storage: flash drives, card readers, USB hard disks (Mass
 * Storage Class, Bulk-Only Transport 1.0, with the SCSI commands of SBC:
 * INQUIRY, TEST UNIT READY, REQUEST SENSE, READ CAPACITY(10), READ(10),
 * WRITE(10), SYNCHRONIZE CACHE(10)). Each logical unit with a medium of 512-byte sectors becomes
 * one of the kernel's disks (kfs.h, numbers DISK_USB0 on): the disk cache
 * and the FAT driver serve it as they serve the ATA disks, and its FAT
 * volumes get the first free drive letters (kfs_disk_added). A unit whose
 * medium can be taken out (INQUIRY's RMB bit: a card reader, most sticks)
 * goes to IOS as a removable disk instead (ios.c), also when it is empty.
 * A command that finds another medium, or none, fails and is not sent
 * again: what was meant for the old one must not reach the new one. CBI
 * devices (USB floppy drives) are not handled. */
#include "kernel.h"
#include "kfs.h"
#include "usb.h"

struct msd {
    struct usb_dev *d;
    u8 iface, ep_in, ep_out, nluns;
    u32 tag;
};

struct udisk {
    struct msd *m;
    u8 used, lun, gone;
    u8 rmb;                         /* removable medium */
    u8 changed;                     /* another medium, or none, since usbmsd_ready last said so */
    u8 synced;                      /* SYNCHRONIZE CACHE went well once */
    u8 nosync;                      /* the device does not know it: not sent again */
    u32 wrote;                      /* vtd_ms of the last WRITE */
    u32 seen;                       /* vtd_ms of the last command that went well */
    u64 sectors;                    /* 0: no medium */
    char name[25];
};
static struct udisk udisks[USBD_MAX];

static void put_be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

static void reset_recovery(struct msd *m)
{
    usb_control(m->d, RT_CLASS | RT_IFACE, 0xFF, 0, m->iface, 0, NULL);
    usb_delay(10);
    usb_clear_halt(m->d, m->ep_in);
    usb_clear_halt(m->d, m->ep_out);
}

/* one command, whose status comes within ms: 0 passed, 1 failed (sense
 * data waits), -1 the transport broke */
static int bot_ms(struct msd *m, u8 lun, const u8 *cdb, u32 cdblen, void *data, u32 len, int in, u32 ms)
{
    struct usb_dev *d = m->d;
    u8 cbw[31] = { 'U', 'S', 'B', 'C' };
    u32 tag = ++m->tag;
    memcpy(cbw + 4, &tag, 4);
    memcpy(cbw + 8, &len, 4);
    cbw[12] = in ? 0x80 : 0;
    cbw[13] = lun;
    cbw[14] = (u8)cdblen;
    memcpy(cbw + 15, cdb, cdblen);
    int r = usb_bulk(d, m->ep_out, cbw, 31, 2000);
    if (r != 31) {
        if (!d->gone)
            reset_recovery(m);
        return -1;
    }
    if (len) {
        u8 ep = in ? m->ep_in : m->ep_out;
        r = usb_bulk(d, ep, data, len, 20000);
        if (r == USB_STALL)
            usb_clear_halt(d, ep);
        else if (r < 0 || (!in && (u32)r < len)) {
            if (!d->gone)
                reset_recovery(m);
            return -1;
        }
    }
    u8 csw[13];
    r = usb_bulk(d, m->ep_in, csw, 13, ms);
    if (r == USB_STALL) {
        usb_clear_halt(d, m->ep_in);
        r = usb_bulk(d, m->ep_in, csw, 13, ms);
    }
    u32 ctag;
    memcpy(&ctag, csw + 4, 4);
    if (r != 13 || csw[0] != 'U' || csw[1] != 'S' || csw[2] != 'B' || csw[3] != 'S' || ctag != tag || csw[12] > 1) {
        if (!d->gone)
            reset_recovery(m);
        return -1;
    }
    return csw[12];
}

static int bot(struct msd *m, u8 lun, const u8 *cdb, u32 cdblen, void *data, u32 len, int in)
{
    return bot_ms(m, lun, cdb, cdblen, data, len, in, 5000);
}

static int sense(struct msd *m, u8 lun, u8 *key, u8 *asc)
{
    u8 cdb[6] = { 0x03, 0, 0, 0, 18, 0 }, s[18];
    memset(s, 0, sizeof s);
    if (bot(m, lun, cdb, 6, s, 18, 1))
        return -1;
    *key = s[2] & 15;
    *asc = s[12];
    return 0;
}

/* Does this answer leave open which medium is in? A device tells of a change
 * once, and a reset (29h) told in its place hides it: any unit attention of
 * a removable disk counts, and so does an answer that got lost (key 0). */
static int medium_open(const struct udisk *u, u8 key, u8 asc)
{
    return (u->rmb && (key == 6 || !key)) || (key == 6 && asc == 0x28) || (key == 2 && asc == 0x3A);
}

/* A command, once more after a unit attention or a broken transport. For
 * a disk in use (u) what may be a change of the medium ends it, and
 * every later one until usbmsd_ready has told. */
static int cmd(struct msd *m, struct udisk *u, u8 lun, const u8 *cdb, u32 cdblen, void *data, u32 len, int in)
{
    for (u32 t = 0; t < 3; t++) {
        int r = bot(m, lun, cdb, cdblen, data, len, in);
        if (!r) {
            if (u)
                u->seen = vtd_ms();
            return 0;
        }
        if (m->d->gone)
            return -1;
        u8 key = 0, asc = 0;
        int told = r == 1 && !sense(m, lun, &key, &asc);
        if (u && medium_open(u, key, asc)) {
            u->changed = 1;
            if (key == 2)
                u->sectors = 0;
            return -1;
        }
        if (!told)
            continue;
        if (key != 6 && key != 2)
            return -1;              /* a real error, not a reset or "becoming ready" */
    }
    return -1;
}

int usbmsd_rw_(u32 i, u64 lba, u32 n, void *buf, int write)
{
    struct udisk *u = &udisks[i];
    if (i >= USBD_MAX || !u->used || u->gone || u->changed || lba + n > u->sectors)
        return -1;
    u8 *p = buf;
    while (n) {
        u32 k = n > 128 ? 128 : n;
        u8 cdb[10] = { (u8)(write ? 0x2A : 0x28), 0 };
        put_be32(cdb + 2, (u32)lba);
        cdb[7] = (u8)(k >> 8);
        cdb[8] = (u8)k;
        if (write)
            u->wrote = vtd_ms();
        if (cmd(u->m, u, u->lun, cdb, 10, p, k * 512, !write)) {
            kprintf("usbmsd: %s: %s of %u sectors at %u failed\n", u->name, write ? "write" : "read", k, (u32)lba);
            return -1;
        }
        lba += k;
        n -= k;
        p += k * 512;
    }
    return 0;
}

/* What the drive keeps in its own cache goes to the medium: 0, or -1 if
 * that failed. Many sticks and bridges do not know the command. One that
 * refuses it as illegal, or breaks off or gives no reason the first time
 * it is asked, counts as a device without it and is not asked again (our
 * choice), or every flush would fail or wait on it. An error of the
 * medium or the hardware is always one, and after a success any is. */
int usbmsd_flush_(u32 i)
{
    if (i >= USBD_MAX || !udisks[i].used || udisks[i].nosync)
        return 0;
    struct udisk *u = &udisks[i];
    if (u->gone || u->changed)
        return -1;
    for (u32 t = 0; t < 3; t++) {
        u8 cdb[10] = { 0x35 }, key = 0, asc = 0;    /* from block 0 on, all */
        int r = bot_ms(u->m, u->lun, cdb, 10, NULL, 0, 0, u->synced ? 20000 : 5000);
        if (!r) {
            u->synced = 1;
            u->seen = vtd_ms();
            return 0;
        }
        if (u->m->d->gone)
            return -1;
        int told = r == 1 && !sense(u->m, u->lun, &key, &asc);
        if (medium_open(u, key, asc)) {
            u->changed = 1;
            if (key == 2)
                u->sectors = 0;
            if (key || u->synced)
                return -1;
        }
        if (told) {
            if (key == 6 || key == 2)
                continue;           /* a reset, or "becoming ready" */
            if (key && key != 5)
                break;
        }
        if (key == 5 || !u->synced) {
            u->nosync = 1;
            kprintf("usbmsd: %s: no SYNCHRONIZE CACHE (sense %x/%x)\n", u->name, key, asc);
            return 0;
        }
    }
    kprintf("usbmsd: %s: SYNCHRONIZE CACHE failed\n", u->name);
    return -1;
}

u32 usbmsd_quiet_(u32 i) { return i < USBD_MAX && udisks[i].used ? vtd_ms() - udisks[i].wrote : ~0u; }

u64 usbmsd_sectors_(u32 i)
{
    return i < USBD_MAX && udisks[i].used && !udisks[i].gone ? udisks[i].sectors : 0;
}

/* READ CAPACITY: 0 and the sectors, -1 no answer, 1 not 512 bytes each */
static int capacity(struct msd *m, u8 lun, u64 *sectors, u32 *bs)
{
    u8 cap[8], cdb[10] = { 0x25 };
    if (cmd(m, NULL, lun, cdb, 10, cap, 8, 1))
        return -1;
    u32 last = be32(cap);
    *bs = be32(cap + 4);
    if (*bs != 512 || last == 0xFFFFFFFFu)
        return 1;
    *sectors = (u64)last + 1;
    return 0;
}

int usbmsd_removable_(u32 i) { return i < USBD_MAX && udisks[i].used && udisks[i].rmb; }
const char *usbmsd_name_(u32 i) { return i < USBD_MAX ? udisks[i].name : ""; }
u32 usbmsd_seen_(u32 i) { return i < USBD_MAX ? udisks[i].seen : 0; }
int usbmsd_changed_(u32 i) { return i >= USBD_MAX || !udisks[i].used || udisks[i].changed; }

/* The medium of a removable disk: 0 the one the last answer was about,
 * 1 another one may be in since then (said once), 2 none, -1 the device
 * went or does not answer. */
int usbmsd_ready_(u32 i)
{
    struct udisk *u = &udisks[i];
    if (i >= USBD_MAX || !u->used || u->gone)
        return -1;
    for (u32 t = 0; t < 4; t++) {
        u8 tur[6] = { 0 }, key = 0, asc = 0;
        int r = bot(u->m, u->lun, tur, 6, NULL, 0, 0);
        if (u->m->d->gone)
            return -1;
        if (!r) {
            u->seen = vtd_ms();
            if (!u->changed)
                return 0;
            u64 n = 0;
            u32 bs;
            if (capacity(u->m, u->lun, &n, &bs))
                n = 0;
            u->sectors = n;
            u->changed = 0;
            return 1;
        }
        int told = r == 1 && !sense(u->m, u->lun, &key, &asc);
        if (medium_open(u, key, asc))
            u->changed = 1;
        if (!told)
            continue;
        if (key == 2 && asc == 0x3A) {
            u->sectors = 0;
            return 2;
        }
        if (key == 2)
            usb_delay(100);         /* spinning up */
    }
    return -1;
}

/* a logical unit: 1 if it became a disk */
static int unit(struct msd *m, u8 lun)
{
    u8 inq[36];
    memset(inq, 0, sizeof inq);
    u8 c6[6] = { 0x12, 0, 0, 0, 36, 0 };
    if (cmd(m, NULL, lun, c6, 6, inq, 36, 1))
        return 0;
    u8 type = inq[0] & 0x1F;
    if ((inq[0] >> 5) != 0 || (type != 0 && type != 0x0E && type != 0x07))
        return 0;                   /* not a disk (a CD-ROM, nothing at this LUN) */
    /* ready: some sticks take a few seconds after power on */
    int ready = 0;
    u32 t = vtd_ms();
    while (!ready && vtd_ms() - t < 3000) {
        u8 tur[6] = { 0 };
        int r = bot(m, lun, tur, 6, NULL, 0, 0);
        if (r == 0) {
            ready = 1;
            break;
        }
        u8 key = 0, asc = 0;
        if (r < 0 || sense(m, lun, &key, &asc))
            break;
        if (key == 2 && asc == 0x3A)
            break;                  /* no medium */
        usb_delay(100);
    }
    u8 rmb = inq[1] >> 7;
    u64 sectors = 0;
    u32 bs = 0;
    int c = ready ? capacity(m, lun, &sectors, &bs) : -1;
    if (c < 0) {
        kprintf("usbmsd: LUN %u: no medium\n", lun);
        if (!rmb)
            return 0;
    } else if (c) {
        kprintf("usbmsd: LUN %u: sectors of %u bytes, not used\n", lun, bs);
        if (!rmb)
            return 0;
    }
    u32 i = 0;
    while (i < USBD_MAX && (udisks[i].used || kfs_disk_busy(DISK_USB0 + i)))
        i++;
    if (i == USBD_MAX) {
        kprintf("usbmsd: no room for another disk\n");
        return 0;
    }
    struct udisk *u = &udisks[i];
    memset(u, 0, sizeof *u);
    u->m = m;
    u->lun = lun;
    u->sectors = sectors;
    u->rmb = rmb;
    u32 k = 0;
    for (u32 j = 8; j < 32 && k < 24; j++)
        if (inq[j] >= ' ' && inq[j] < 127 && !(inq[j] == ' ' && (!k || u->name[k - 1] == ' ')))
            u->name[k++] = (char)inq[j];
    while (k && u->name[k - 1] == ' ')
        k--;
    u->name[k] = 0;
    u->used = 1;
    kprintf("usbmsd: disk %u: %s, %u MiB\n", DISK_USB0 + i, u->name, (u32)(u->sectors >> 11));
    kfs_disk_added(DISK_USB0 + i);
    return 1;
}

static int probe(struct usb_dev *d, const u8 *ifd, const u8 *end, void **priv)
{
    if (ifd[5] != 8 || ifd[7] != 0x50)
        return 0;                   /* mass storage, bulk-only */
    u8 sub = ifd[6];
    if (sub != 6 && sub != 5 && sub != 2 && sub != 4 && sub != 1)
        return 0;
    struct msd *m = heap_alloc(sizeof *m, 1);
    if (!m)
        return 0;
    m->d = d;
    m->iface = ifd[2];
    for (const u8 *ep = usb_next_desc(ifd, end, DT_ENDPOINT); ep; ep = usb_next_desc(ep, end, DT_ENDPOINT))
        if ((ep[3] & 3) == 2)
            *(ep[2] & 0x80 ? &m->ep_in : &m->ep_out) = ep[2];
    if (!m->ep_in || !m->ep_out) {
        heap_free(m);
        return 0;
    }
    u8 maxlun = 0;
    if (usb_control(d, RT_IN | RT_CLASS | RT_IFACE, 0xFE, 0, m->iface, 1, &maxlun) != 1 || maxlun > 7)
        maxlun = 0;                 /* a stall here means one LUN */
    m->nluns = (u8)(maxlun + 1);
    for (u8 l = 0; l < m->nluns; l++)
        unit(m, l);
    *priv = m;
    return 1;
}

static void gone(struct usb_dev *d, void *priv)
{
    (void)d;
    struct msd *m = priv;
    for (u32 i = 0; i < USBD_MAX; i++)
        if (udisks[i].used && udisks[i].m == m) {
            udisks[i].gone = 1;
            kfs_disk_gone(DISK_USB0 + i);
            udisks[i].used = 0;
            udisks[i].m = NULL;
        }
    heap_free(m);
}

const struct usb_driver usb_msd_driver = { "mass storage", probe, gone };
