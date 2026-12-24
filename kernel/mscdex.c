/* SPDX-License-Identifier: GPL-2.0-or-later
 * MSCDEX for DOS programs: INT 2Fh AH=15h and the device requests of its
 * driver, on the CD-ROM drives IOS knows. */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"
#include "ifs.h"
#include "ios.h"

/* MSCDEX's device calls (docs/cleanroom/isofs.md, "MSCDEX for DOS"):
 * a device driver header that stands for our drives (1501h gives its
 * address, IOCTL input 0 too), and the requests of 1510h answered here,
 * on the disc IFSMgr mounted. A program may also call the driver itself
 * (Mortal Kombat 3 does): the strategy entry keeps the request's address,
 * the interrupt entry hands it to INT 2Fh AX=1510h with CX=FFFFh, which
 * finds the drive from the request's subunit (mscdex). */
static uptr cd_hdr;                 /* 0: not made yet, 1: no room */

#define CD_HDR_SIZE 0x3B
#define CD_REQ 0x37                 /* where the strategy entry keeps ES:BX */

static u32 cd_header(void)
{
    if (!cd_hdr) {
        uptr a = vmm_global_v86(CD_HDR_SIZE);  /* paragraph aligned: entries are offsets from its segment */
        if (a) {
            static const u8 h[CD_HDR_SIZE] = {
                0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0xC8, 0x14, 0, 0x1F, 0,
                'W', '9', '8', 'R', 'W', 'C', 'D', ' ', 0, 0,
                0x2E, 0x89, 0x1E, CD_REQ, 0,        /* 14: mov cs:[req], bx */
                0x2E, 0x8C, 0x06, CD_REQ + 2, 0,    /*     mov cs:[req+2], es */
                0xCB,                               /*     retf */
                0x9C, 0x50, 0x53, 0x51, 0x06,       /* 1F: pushf, push ax bx cx es */
                0x2E, 0xC4, 0x1E, CD_REQ, 0,        /*     les bx, cs:[req] */
                0xB8, 0x10, 0x15,                   /*     mov ax, 1510h */
                0xB9, 0xFF, 0xFF,                   /*     mov cx, FFFFh: by subunit */
                0xCD, 0x2F,                         /*     int 2Fh */
                0x07, 0x59, 0x5B, 0x58, 0x9D,       /*     pop es cx bx ax, popf */
                0xCB,                               /*     retf */
                0, 0, 0, 0,                         /* 37: the request */
            };
            for (u32 i = 0; i < CD_HDR_SIZE; i++)
                poke8(a + i, h[i]);
        }
        cd_hdr = a ? a : 1;
    }
    return cd_hdr == 1 ? 0 : (u32)(cd_hdr >> 4) << 16;
}

/* Global V86 data can only be had while the system initialises: the
 * header is made then, whether a program asks for it later or not. */
void kfs_v86_reserve(void) { cd_header(); }

/* a Red Book address (frame, second, minute, 0) of block lba */
static u32 msf(u32 lba)
{
    lba += 150;
    return (lba / 4500) << 16 | (lba / 75 % 60) << 8 | lba % 75;
}

/* The disc's table of contents from the drive (READ TOC), for the audio
 * disc and track IOCTLs: games look at the tracks of their disc (Mortal
 * Kombat 3 checks all 47 before it starts). 0 if the drive cannot say
 * (not the kernel's driver, an error): then one data track is answered. */
static u8 toc[4 + 100 * 8];

static u32 cd_toc(u32 d)
{
    int i = ios_drive_atapi(d);
    if (i < 0 || atapi_toc((u32)i, toc, sizeof toc))
        return 0;
    u32 n = ((u32)toc[0] << 8 | toc[1]) + 2;
    if (n < 12 || toc[2] < 1 || toc[3] < toc[2] || toc[3] > 99)
        return 0;
    n = (n - 4) / 8;
    return n > 100 ? 100 : n;
}

/* entry k of the TOC as MSCDEX gives an address: frame, second, minute, 0 */
static u32 toc_msf(u32 k)
{
    const u8 *e = &toc[4 + k * 8];
    return (u32)e[5] << 16 | (u32)e[6] << 8 | e[7];
}

/* CD audio through the drive (MMC PLAY AUDIO MSF, PAUSE/RESUME, STOP,
 * READ SUB-CHANNEL): the drive plays to its analogue output, as under
 * MSCDEX. One play at a time for all VMs, as there is one drive head. */
static struct {
    u8 playing, paused;
    u32 start, end;                 /* blocks (LBA) of the last play: [start, end) */
} cda;

static u32 lba_of(u32 rb)           /* Red Book frame, second, minute -> block */
{
    u32 f = ((rb >> 16 & 0xFF) * 60 + (rb >> 8 & 0xFF)) * 75 + (rb & 0xFF);
    return f >= 150 ? f - 150 : 0;
}

static u32 cd_cmd(u32 d, const u8 *cdb, void *buf, u32 len)
{
    int i = ios_drive_atapi(d);
    return i < 0 ? 0x20000 : atapi_audio((u32)i, cdb, buf, len);
}

/* READ SUB-CHANNEL, current position (MSF): the drive's audio status
 * (11h playing, 12h paused, 13h done, 14h error, 15h none) */
static u8 subq[16];
static int cd_subq(u32 d)
{
    u8 c[12] = { 0x42, 0x02, 0x40, 0x01, 0, 0, 0, 0, sizeof subq };
    memset(subq, 0, sizeof subq);
    if (cd_cmd(d, c, subq, sizeof subq))
        return -1;
    if (cda.playing && subq[1] != 0x11 && subq[1] != 0x12)
        cda.playing = cda.paused = 0;          /* the play has ended */
    return subq[1];
}

static u8 to_bcd(u32 v) { return (u8)(v / 10 << 4 | v % 10); }

/* a request header at hb for CD-ROM drive d: its status word */
static u16 cd_request(u32 d, u32 hb);
static u16 cd_request_busy(u32 d, u32 hb)
{
    u16 st = cd_request(d, hb);
    if (cda.playing && !cda.paused && cd_subq(d) == 0x11)
        st |= 0x0200;               /* busy: audio is playing */
    return st;
}

static u16 cd_request(u32 d, u32 hb)
{
    u8 cmd = peek8(V(hb + 2));
    u32 xa = LIN(peek16(V(hb + 0x10)), peek16(V(hb + 0x0E)));
    u32 blocks = isofs_blocks(d);
    int disc = ifs_disc(d) || blocks;
    switch (cmd) {
    case 3: {                       /* IOCTL input: the control block's first byte says what */
        u8 code = peek8(V(xa));
        if (!disc && (code == 8 || code == 10 || code == 11 || code == 15))
            return 0x8100 | 0x0C;       /* no disc: general failure */
        switch (code) {
        case 0:                     /* the device header's address */
            poke32(V(xa + 1), cd_header());
            break;
        case 1:                     /* where the head is */
            poke32(V(xa + 2), 0);
            break;
        case 4:                     /* audio channels: 0-3 at full volume */
            for (u32 i = 0; i < 4; i++) {
                poke8(V(xa + 1 + i * 2), (u8)i);
                poke8(V(xa + 2 + i * 2), 0xFF);
            }
            break;
        case 5:                     /* the drive's own bytes: none */
            poke8(V(xa + 1), 0);
            break;
        case 6:                     /* what the drive can do, as Windows 98 has it: door
                                     * locked, cooked reads, data and audio, prefetching,
                                     * channel control, HSG and Red Book; with no disc
                                     * also bits 0-2, 10 and 11; bit 14: playing */
            poke32(V(xa + 1), !disc ? 0x0F97u : 0x0390u | (cda.playing && !cda.paused && cd_subq(d) == 0x11 ? 0x4000u : 0));
            break;
        case 7:                     /* sector size: cooked 2048, raw 2352 */
            poke16(V(xa + 2), peek8(V(xa + 1)) ? 2352 : 2048);
            break;
        case 8: {                   /* the volume's size: where the lead-out starts, from 00:00:00 */
            u32 n = cd_toc(d), end = blocks + 150;
            for (u32 k = 0; k < n; k++)
                if (toc[4 + k * 8 + 2] == 0xAA)
                    end = lba_of(toc_msf(k)) + 150;
            poke32(V(xa + 1), end);
            break;
        }
        case 9:                     /* media changed: FFh yes, told once; 1 no */
            poke8(V(xa + 1), ifs_disc_new(d) ? 0xFF : 1);
            break;
        case 10: {                  /* audio disc: first and last track, the lead-out */
            u32 n = cd_toc(d);
            for (u32 k = 0; k < n; k++)
                if (toc[4 + k * 8 + 2] == 0xAA) {
                    poke8(V(xa + 1), toc[2]);
                    poke8(V(xa + 2), toc[3]);
                    poke32(V(xa + 3), toc_msf(k));
                    goto toc_done;
                }
            poke8(V(xa + 1), 1);    /* the drive did not say: track 1 (data) */
            poke8(V(xa + 2), 1);
            poke32(V(xa + 3), msf(blocks));
        toc_done:
            break;
        }
        case 11: {                  /* a track: its start and control/ADR (41h data) */
            u32 t = peek8(V(xa + 1)), n = cd_toc(d);
            for (u32 k = 0; k < n; k++)
                if (toc[4 + k * 8 + 2] == t && t != 0xAA) {
                    u8 ca = toc[4 + k * 8 + 1];     /* ADR high nibble, control low */
                    poke32(V(xa + 2), toc_msf(k));
                    poke8(V(xa + 6), (u8)(ca << 4 | ca >> 4));
                    goto track_done;
                }
            if (n || t != 1)
                return 0x8100 | 0x02;       /* no such track */
            poke32(V(xa + 2), msf(0));
            poke8(V(xa + 6), 0x41);
        track_done:
            break;
        }
        case 12:                    /* Q channel: control/ADR, track and index (BCD),
                                     * the time in the track and on the disc */
            for (u32 i = 1; i < 11; i++)
                poke8(V(xa + i), 0);
            if (cd_subq(d) < 0) {
                poke8(V(xa + 1), 0x41);
                poke8(V(xa + 2), 1);
                poke8(V(xa + 3), 1);
                break;
            }
            poke8(V(xa + 1), (u8)(subq[5] << 4 | subq[5] >> 4));
            poke8(V(xa + 2), to_bcd(subq[6]));
            poke8(V(xa + 3), to_bcd(subq[7]));
            poke8(V(xa + 4), subq[13]);     /* relative: minute, second, frame */
            poke8(V(xa + 5), subq[14]);
            poke8(V(xa + 6), subq[15]);
            poke8(V(xa + 8), subq[9]);      /* absolute */
            poke8(V(xa + 9), subq[10]);
            poke8(V(xa + 10), subq[11]);
            break;
        case 15:                    /* audio status: 0 playing, 1 paused, 2 stopped; where
                                     * the last play or resume starts and its last block */
            cd_subq(d);
            poke16(V(xa + 1), !cda.playing ? 2 : cda.paused ? 1 : 0);
            poke32(V(xa + 3), msf(cda.start));
            poke32(V(xa + 7), msf(cda.end ? cda.end - 1 : 0));
            break;
        default:
            return 0x8100 | 0x03;   /* unknown command */
        }
        return 0x0100;
    }
    case 12: {                      /* IOCTL output: eject, (un)lock, close the tray; others (reset, ...): done */
        u8 code = peek8(V(xa));
        u8 door[12] = { 0x1B, 0, 0, 0, code ? 3 : 2 }, lock[12] = { 0x1E, 0, 0, 0, 0 };
        if (code == 1)
            lock[4] = peek8(V(xa + 1)) & 1;
        if (code == 0 || code == 1)
            cd_cmd(d, lock, NULL, 0);
        if (code == 0 || code == 5)
            cda.playing = cda.paused = 0;
        if (code == 0 || code == 5) {
            u32 e = cd_cmd(d, door, NULL, 0);
            ifs_door(d);
            if (e)
                return 0x8100 | 0x0C;
        }
        return 0x0100;
    }
    case 13: case 14:               /* open, close */
    case 131:                       /* seek */
        return 0x0100;
    case 132: {                     /* play audio from a block, so many blocks */
        u32 at = peek32(V(hb + 0x0E)), n = peek32(V(hb + 0x12));
        if (peek8(V(hb + 0x0D)) == 1)
            at = lba_of(at);
        if (!n)
            return 0x0100;
        u32 a = msf(at), b = msf(at + n - 1);   /* SE's drives get the last block to play */
        u8 c[12] = { 0x47, 0, 0, (u8)(a >> 16), (u8)(a >> 8), (u8)a, (u8)(b >> 16), (u8)(b >> 8), (u8)b };
        if (cd_cmd(d, c, NULL, 0))
            return 0x8100 | 0x0C;   /* general failure: no audio there, or no drive */
        cda.playing = 1;
        cda.paused = 0;
        cda.start = at;
        cda.end = at + n;
        return 0x0300;              /* done, busy: playing */
    }
    case 133: {                     /* stop audio: a play pauses, a paused one is reset */
        if (cda.playing && !cda.paused && cd_subq(d) == 0x11) {
            u8 c[12] = { 0x4B, 0, 0, 0, 0, 0, 0, 0, 0 };
            cda.start = lba_of((u32)subq[9] << 16 | (u32)subq[10] << 8 | subq[11]);
            cd_cmd(d, c, NULL, 0);
            cda.paused = 1;         /* the resume starts here */
            return 0x0100;
        }
        u8 c[12] = { 0x4E };
        if (cda.playing)
            cd_cmd(d, c, NULL, 0);
        cda.playing = cda.paused = 0;
        return 0x0100;
    }
    case 136: {                     /* resume a paused play */
        if (!cda.playing || !cda.paused)
            return 0x8100 | 0x02;
        u8 c[12] = { 0x4B, 0, 0, 0, 0, 0, 0, 0, 1 };
        if (cd_cmd(d, c, NULL, 0))
            return 0x8100 | 0x0C;
        cda.paused = 0;
        return 0x0300;
    }
    case 128: case 130: {           /* read long (130: prefetch) */
        u32 n = peek16(V(hb + 0x12)), at = peek32(V(hb + 0x14));
        if (peek8(V(hb + 0x0D)) == 1)        /* Red Book: minute, second, frame */
            at = ((at >> 16 & 0xFF) * 60 + (at >> 8 & 0xFF)) * 75 + (at & 0xFF) - 150;
        if (peek8(V(hb + 0x18)))
            return 0x8100 | 0x03;   /* raw reads: no */
        if (cmd == 130 || !n)
            return 0x0100;
        if (!blocks)
            return 0x8100 | 0x02;   /* not ready */
        return isofs_read(d, at, n, V(xa)) ? (0x8100 | 0x08) : 0x0100;  /* sector not found */
    }
    }
    return 0x8100 | 0x03;
}

/* MSCDEX's INT 2Fh calls for the CD-ROM drives IOS knows, as Windows 98
 * answers them in its virtual machines (docs/cleanroom/isofs.md): the
 * install check (1500h), the drive device list (1501h), the volume
 * descriptors (1505h), absolute reads (1508h), "is it a CD-ROM drive"
 * (150Bh), the version (150Ch), the drive letters (150Dh) and device
 * requests (1510h). Others go on to DOS. */
int mscdex(struct regs *r)
{
    u32 n = 0, first = 0, fn = r->eax & 0xFF;
    for (u32 d = 0; d < 26; d++)
        if (ios_drive_cd(d) && ifs_drive_mask() >> d & 1) {
            if (!n++)
                first = d;
        }
    if (!n)
        return 0;
    switch (fn) {
    case 0x00:
        r->ebx = (r->ebx & ~0xFFFFu) | n;
        r->ecx = (r->ecx & ~0xFFFFu) | first;
        return 1;
    case 0x0B: {
        u32 d = r->ecx & 0xFFFF;
        r->eax = (r->eax & ~0xFFFFu) | (d < 26 && ios_drive_cd(d) && (ifs_drive_mask() >> d & 1) ? 0x5AD8 : 0);
        r->ebx = (r->ebx & ~0xFFFFu) | 0xADAD;
        return 1;
    }
    case 0x0C:
        r->ebx = (r->ebx & ~0xFFFFu) | 0x0215;      /* 2.21 */
        return 1;
    case 0x0D: {
        u32 at = LIN(r->v86_es, r->ebx);
        for (u32 d = 0; d < 26; d++)
            if (ios_drive_cd(d) && ifs_drive_mask() >> d & 1)
                poke8(V(at++), (u8)d);
        return 1;
    }
    case 0x01: {                    /* subunit and device header of each drive */
        u32 at = LIN(r->v86_es, r->ebx), h = cd_header(), i = 0;
        for (u32 d = 0; d < 26; d++)
            if (ios_drive_cd(d) && ifs_drive_mask() >> d & 1) {
                poke8(V(at), (u8)i++);
                poke32(V(at + 1), h);
                at += 5;
            }
        return 1;
    }
    }
    /* calls for one drive (CX): error 15 if it is not one of ours. The
     * driver's own interrupt entry (cd_header) passes FFFFh: the drive
     * is the request's subunit, counted as in 1501h. */
    u32 d = r->ecx & 0xFFFF;
    if (fn == 0x10 && d == 0xFFFF) {
        u32 sub = peek8(V(LIN(r->v86_es, r->ebx) + 1)), i = 0;
        for (u32 k = 0; k < 26; k++)
            if (ios_drive_cd(k) && ifs_drive_mask() >> k & 1 && i++ == sub) {
                d = k;
                break;
            }
        if (d == 0xFFFF) {
            poke16(V(LIN(r->v86_es, r->ebx) + 3), 0x8100 | 0x01);  /* unknown unit */
            return 1;
        }
    }
    int ours = d < 26 && ios_drive_cd(d) && (ifs_drive_mask() >> d & 1);
    switch (fn) {
    case 0x05: case 0x08: case 0x10:
        break;
    default:
        return 0;
    }
    if (!ours) {
        if (fn == 0x10)
            return 0;
        SET16(r->eax, 15);
        r->eflags |= EFL_CF;
        return 1;
    }
    r->eflags &= ~EFL_CF;
    switch (fn) {
    case 0x05: {                    /* volume descriptor DX into ES:BX: AX 1, or FFh at the end */
        u32 i = r->edx & 0xFFFF;
        if (isofs_read(d, 16 + i, 1, V(LIN(r->v86_es, r->ebx)))) {
            SET16(r->eax, 21);      /* not ready */
            r->eflags |= EFL_CF;
            return 1;
        }
        u8 t = peek8(V(LIN(r->v86_es, r->ebx)));
        SET16(r->eax, t == 0xFF ? 0xFF : t == 1 ? 1 : 0);
        return 1;
    }
    case 0x08: {                    /* DX sectors from SI:DI into ES:BX */
        u32 at = (r->esi & 0xFFFF) << 16 | (r->edi & 0xFFFF);
        KIO_GATE(r, isofs_probe_blocks(d, at, r->edx & 0xFFFF), return 2);
        if (isofs_read(d, at, r->edx & 0xFFFF, V(LIN(r->v86_es, r->ebx)))) {
            SET16(r->eax, 21);
            r->eflags |= EFL_CF;
        }
        return 1;
    }
    case 0x10: {                    /* a device request at ES:BX */
        u32 hb = LIN(r->v86_es, r->ebx);
        if (peek8(V(hb + 2)) == 128 && !peek8(V(hb + 0x18))) {     /* read long (cd_request) */
            u32 n = peek16(V(hb + 0x12)), at = peek32(V(hb + 0x14));
            if (peek8(V(hb + 0x0D)) == 1)
                at = ((at >> 16 & 0xFF) * 60 + (at >> 8 & 0xFF)) * 75 + (at & 0xFF) - 150;
            KIO_GATE(r, isofs_probe_blocks(d, at, n), return 2);
        }
        poke16(V(hb + 3), cd_request_busy(d, hb));
        return 1;
    }
    }
    return 0;
}
