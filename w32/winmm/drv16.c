/* Native Windows 98 sound drivers: the 16-bit MMSYSTEM installable
 * drivers (.DRV) that a Windows 98 sound card INF installs next to its
 * VxD. W16HOST.DLL loads the driver; WINMM talks to it the way MMSYSTEM
 * does: DriverProc for the driver's life (DRV_LOAD, DRV_ENABLE, DRV_OPEN)
 * and its wodMessage / widMessage entry points for the devices, with
 * 16-bit wave headers. Specification: docs/cleanroom/mmsystem-drivers.md.
 *
 * The rest of WINMM sees a chip that plays card.ring over and over
 * (card.c), as with the WDM backend (wdm.c): the ring is cut into pieces
 * of about 20 ms; each piece is copied (with the mixer's volume applied)
 * into a wave header of our own and written to the driver, NQ of them at
 * a time. A header the driver marks WHDR_DONE is written again with the
 * next piece. The "chip's position" comes from WODM_GETPOS in bytes
 * (modulo the ring), so it follows what the card has played, not what was
 * handed over; while paused it stays where the pause found it.
 * Recording is the same with WIDM_ADDBUFFER: what a finished header
 * holds is copied into rec.ring, and the position is the end of it.
 *
 * Callbacks: the headers are opened with CALLBACK_NULL and WINMM looks
 * at their WHDR_DONE flags from its pump, so nothing of WINMM runs at the
 * driver's interrupt time.
 *
 * Which driver: the registry, as Windows 98 keeps it. A sound card's
 * driver key (HKLM\System\CurrentControlSet\Services\Class\MEDIA\NNNN)
 * lists its drivers under Drivers\wave\<file>; the card's device node is
 * the HKLM\Enum key whose Driver value names MEDIA\NNNN, and the kernel's
 * CONFIGMG gives its handle (vendor API 448h). W98RW_DRV16=FILE.DRV picks
 * a driver by hand (also one without a device node: then the node is 0).
 *
 * The driver stays loaded until WINMM is unloaded (process end):
 * drv16_unload closes the devices and sends DRVM_EXIT, DRV_CLOSE,
 * DRV_DISABLE and DRV_FREE, so its VxD stops calling back into the ended
 * program.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

typedef u32 segptr;
#define HI(x) ((u16)((u32)(x) >> 16))
#define LO(x) ((u16)(u32)(x))

#define DRVM_INIT 100
#define DRVM_EXIT 101
#define W_GETNUMDEVS 3                  /* WODM_; WIDM_ are 47 more */
#define W_GETDEVCAPS 4
#define W_OPEN 5
#define W_CLOSE 6
#define W_PREPARE 7
#define W_UNPREPARE 8
#define WODM_WRITE_ 9
#define WODM_PAUSE_ 10
#define WODM_RESTART_ 11
#define W_RESET 12
#define W_GETPOS 13
#define DRVM_ENABLE_ 103                /* DRVM_INIT + 3, with the device node */
#define WIDM_ADDBUFFER_ 56
#define WIDM_START_ 57
#define WIDM_STOP_ 58
#define WIDM_RESET_ 59
#define IN_OFS 47                       /* WIDM_x = WODM_x + 47 for the common ones */

/* the 16-bit structures (Win16 packs them on bytes) */
struct __attribute__((packed)) hdr16 {
    segptr data;
    u32 len, recorded, user, flags, loops;
    segptr next;
    u32 reserved;
};
struct __attribute__((packed)) opendesc16 {
    u16 hwave;
    segptr format;
    u32 callback, instance;
    u16 mapped_id;
    u32 devnode;
};
struct __attribute__((packed)) caps16 {     /* WAVEOUTCAPS / WAVEINCAPS (no dwSupport) */
    u16 mid, pid, ver;
    char name[32];
    u32 formats;
    u16 channels;
    u32 support;
};
struct __attribute__((packed)) capsex16 {   /* MDEVICECAPSEX */
    u32 size;
    segptr caps;
};

/* W16HOST's API */
static u16 (WINAPI *w_load)(const char *);
static segptr (WINAPI *w_proc)(u16, const char *);
static u32 (WINAPI *w_call)(segptr, const u16 *, int, void *);
static segptr (WINAPI *w_map)(const void *, u32);
static void (WINAPI *w_unmap)(segptr);

#define NQ 4                            /* headers at the driver at once */
#define PIECE_MS 20
#define PIECE_MAX 4096

struct side {
    segptr msg;                         /* wodMessage / widMessage */
    u16 base;                           /* 0 for out, IN_OFS for in */
    u16 dev;                            /* the device number in the driver */
    u32 user;                           /* the driver's instance data from W_OPEN */
    u8 open, running;
    u8 *ring;
    u32 size, piece;
    u32 next;                           /* ring offset of the next piece */
    u32 done;                           /* recording: ring offset up to which data came */
    u32 head, tail;                     /* headers written and finished */
    struct hdr16 h[NQ];
    u8 buf[NQ][PIECE_MAX];
    segptr hp[NQ], bp[NQ];              /* their 16:16 addresses */
    u32 caps_formats;
    u16 caps_ch;
};

static struct {
    char file[80];                      /* the driver file */
    char key[48];                       /* MEDIA\NNNN, "" if picked by hand */
    char dev_id[96];                    /* the device node's id */
    u32 devnode;
    u16 hmod;
    segptr dproc;
    u32 drv_id;                         /* DRV_OPEN's answer */
    segptr fmt;                         /* a WAVEFORMATEX of ours, 16:16 */
    WAVEFORMATEX wf;
    struct opendesc16 od;
    segptr odp;
    struct caps16 caps;
    struct capsex16 cx;
    segptr capsp, cxp;
    struct __attribute__((packed)) { u16 type; u32 val; u8 rest[4]; } mmt;  /* MMTIME, 16-bit */
    segptr mmtp;
} n;
static struct side out = { .base = 0 }, in = { .base = IN_OFS };
extern struct drv drv16_drv;

/* ------------------------------------------------------------ registry */

static LONG (WINAPI *r_open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
static LONG (WINAPI *r_enum)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPSTR, LPDWORD, PFILETIME);
static LONG (WINAPI *r_query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
static LONG (WINAPI *r_close)(HKEY);

static int reg_init(void)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    if (!a)
        return 0;
    r_open = (void *)GetProcAddress(a, "RegOpenKeyExA");
    r_enum = (void *)GetProcAddress(a, "RegEnumKeyExA");
    r_query = (void *)GetProcAddress(a, "RegQueryValueExA");
    r_close = (void *)GetProcAddress(a, "RegCloseKey");
    return r_open && r_enum && r_query && r_close;
}

static int reg_str(HKEY root, const char *key, const char *name, char *out, u32 len)
{
    HKEY k;
    if (r_open(root, key, 0, KEY_READ, &k))
        return 0;
    DWORD type = 0, l = len - 1;
    LONG r = r_query(k, name, NULL, &type, (LPBYTE)out, &l);
    r_close(k);
    if (r || type != REG_SZ)
        return 0;
    out[l < len ? l : len - 1] = 0;
    return out[0] != 0;
}

static int sub(HKEY root, const char *key, DWORD i, char *out, DWORD len)
{
    HKEY k;
    if (r_open(root, key, 0, KEY_READ, &k))
        return 0;
    LONG r = r_enum(k, i, out, &len, NULL, NULL, NULL, NULL);
    r_close(k);
    return r == 0;
}

/* the device node of the HKLM\Enum key (bus\device\instance) whose
 * Driver is drv and that the kernel has a node for (DRVINST's key for a
 * PCI card and the kernel's own one both name the driver) */
static int find_node(const char *drv, char *id, u32 len)
{
    char a[32], b[96], c[48], v[48];
    for (DWORD i = 0; sub(HKEY_LOCAL_MACHINE, "Enum", i, a, sizeof a); i++) {
        char key[160];
        snprintf_(key, sizeof key, "Enum\\%s", a);
        for (DWORD j = 0; sub(HKEY_LOCAL_MACHINE, key, j, b, sizeof b); j++) {
            char kb[160];
            snprintf_(kb, sizeof kb, "Enum\\%s\\%s", a, b);
            for (DWORD k = 0; sub(HKEY_LOCAL_MACHINE, kb, k, c, sizeof c); k++) {
                char kc[220];
                snprintf_(kc, sizeof kc, "%s\\%s", kb, c);
                if (!reg_str(HKEY_LOCAL_MACHINE, kc, "Driver", v, sizeof v) || stricmp_(v, drv))
                    continue;
                snprintf_(id, len, "%s\\%s\\%s", a, b, c);
                u32 dn = 0;
                if (vendor(0x448, &dn, NULL, NULL, (u32)id) == 0 && dn) {
                    n.devnode = dn;
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* the first sound card in the registry with a 16-bit wave driver */
static int find_driver(void)
{
    static const char cls[] = "System\\CurrentControlSet\\Services\\Class\\MEDIA";
    char num[16], key[160], file[64], path[80];
    for (DWORD i = 0; sub(HKEY_LOCAL_MACHINE, cls, i, num, sizeof num); i++) {
        snprintf_(key, sizeof key, "%s\\%s\\Drivers\\wave", cls, num);
        for (DWORD j = 0; sub(HKEY_LOCAL_MACHINE, key, j, file, sizeof file); j++) {
            snprintf_(path, sizeof path, "%s\\%s", key, file);
            char drv[64];
            if (!reg_str(HKEY_LOCAL_MACHINE, path, "Driver", drv, sizeof drv))
                continue;
            u32 l = strlen(drv);
            if (l < 4 || stricmp_(drv + l - 4, ".drv"))
                continue;               /* a 32-bit or WDM driver */
            snprintf_(n.key, sizeof n.key, "MEDIA\\%s", num);
            if (!find_node(n.key, n.dev_id, sizeof n.dev_id)) {
                dbgout("winmm: %s: no device node of the kernel has the driver %s\n", drv, n.key);
                continue;
            }
            strncpy_(n.file, drv, sizeof n.file);
            return 1;
        }
    }
    return 0;
}

static int has_dir(const char *p)
{
    for (; *p; p++)
        if (*p == '\\' || *p == ':')
            return 1;
    return 0;
}

/* ------------------------------------------------------- calls into it */

static u32 call_proc(u16 msg, u32 l1, u32 l2)
{
    u16 a[9] = { HI(n.drv_id), LO(n.drv_id), (u16)n.hmod, msg, HI(l1), LO(l1), HI(l2), LO(l2) };
    /* DriverProc(DWORD dwDriverId, HDRVR hDriver, UINT msg, LPARAM, LPARAM) */
    return w_call(n.dproc, a, 8, NULL);
}

static u32 msg(struct side *s, u16 m, u32 p1, u32 p2)
{
    if (!s->msg)
        return MMSYSERR_NOTSUPPORTED;
    u16 a[8] = { s->dev, (u16)(m + (m < DRVM_INIT ? s->base : 0)), HI(s->user), LO(s->user), HI(p1), LO(p1),
                 HI(p2), LO(p2) };
    return w_call(s->msg, a, 8, NULL);
}

static int w16_ready(void)
{
    HMODULE h = LoadLibraryA("W16HOST.DLL");
    if (!h)
        return 0;
    int (WINAPI *init)(int) = (void *)GetProcAddress(h, "W16_Init");
    w_load = (void *)GetProcAddress(h, "W16_LoadModule");
    w_proc = (void *)GetProcAddress(h, "W16_GetProcAddress");
    w_call = (void *)GetProcAddress(h, "W16_CallProc");
    w_map = (void *)GetProcAddress(h, "W16_MapLS");
    w_unmap = (void *)GetProcAddress(h, "W16_UnMapLS");
    char tr[4];
    return init && w_load && w_proc && w_call && w_map && w_unmap &&
           !init(env_get("W98RW_W16TRACE", tr, sizeof tr));
}

static void side_setup(struct side *s, const char *entry)
{
    s->msg = w_proc(n.hmod, entry);
    if (!s->msg)
        return;
    /* a Plug and Play driver sets its device node up on DRVM_ENABLE and
     * counts the devices of that node (dwParam1) */
    u32 r = msg(s, DRVM_INIT, 0, n.devnode);
    msg(s, DRVM_ENABLE_, 0, n.devnode);
    u32 num = (u16)msg(s, W_GETNUMDEVS, n.devnode, 0);
    if (!num)
        num = (u16)msg(s, W_GETNUMDEVS, 0, 0);
    dbgout("winmm: %s DRVM_INIT %x, %u devices\n", entry, r, num);
    if (!num || num > 16) {
        s->msg = 0;
        return;
    }
    memset(&n.caps, 0, sizeof n.caps);
    n.cx.size = sizeof n.caps;
    n.cx.caps = n.capsp;
    r = n.devnode ? msg(s, W_GETDEVCAPS, n.cxp, n.devnode) : 1;
    if (r)                              /* a driver that is not Plug and Play: caps, size */
        r = msg(s, W_GETDEVCAPS, n.capsp, sizeof n.caps);
    n.caps.name[31] = 0;
    dbgout("winmm: %s caps %u: \"%s\" formats %x, %u channels\n", entry, r, n.caps.name, n.caps.formats,
           n.caps.channels);
    s->caps_formats = n.caps.formats;
    s->caps_ch = n.caps.channels;
    if (s == &out && n.caps.name[0])
        strncpy_(card.name, n.caps.name, sizeof card.name);
    if (s == &out) {
        card.mid = n.caps.mid;
        card.pid_wave = n.caps.pid;
    }
    for (int i = 0; i < NQ; i++) {
        s->hp[i] = w_map(&s->h[i], sizeof s->h[i]);
        s->bp[i] = w_map(s->buf[i], PIECE_MAX);
    }
}

static int drv16_probe(void)
{
    char want[80];
    if (!reg_init())
        return 0;
    if (env_get("W98RW_DRV16", want, sizeof want)) {
        strncpy_(n.file, want, sizeof n.file);
        n.key[0] = n.dev_id[0] = 0;
    } else if (!find_driver())
        return 0;
    if (!w16_ready())
        return 0;
    /* the system folder, then SYSTEM next to WINMM.DLL (a boot floppy), then as given */
    char path[MAX_PATH];
    n.hmod = 0;
    for (int i = 0; i < 3 && !n.hmod; i++) {
        if (i == 0 && !has_dir(n.file)) {
            UINT l = GetSystemDirectoryA(path, sizeof path - 16);
            snprintf_(path + l, sizeof path - l, "\\%s", n.file);
        } else if (i == 1 && !has_dir(n.file)) {
            DWORD l = GetModuleFileNameA(GetModuleHandleA("WINMM.DLL"), path, sizeof path - 24);
            while (l && path[l - 1] != '\\')
                l--;
            snprintf_(path + l, sizeof path - l, "SYSTEM\\%s", n.file);
        } else if (i == 2)
            strncpy_(path, n.file, sizeof path);
        else
            continue;
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
            continue;
        dbgout("winmm: native driver %s, device node %s (%x)\n", path, n.dev_id, n.devnode);
        n.hmod = w_load(path);
    }
    if (!n.hmod) {
        dbgout("winmm: %s did not load\n", path);
        return 0;
    }
    n.dproc = w_proc(n.hmod, "DriverProc");
    n.capsp = w_map(&n.caps, sizeof n.caps);
    n.cxp = w_map(&n.cx, sizeof n.cx);
    n.mmtp = w_map(&n.mmt, sizeof n.mmt);
    n.fmt = w_map(&n.wf, sizeof n.wf);
    n.odp = w_map(&n.od, sizeof n.od);
    if (n.dproc) {
        u32 r1 = call_proc(DRV_LOAD, 0, 0);
        u32 r2 = call_proc(DRV_ENABLE, 0, 0);
        n.drv_id = call_proc(DRV_OPEN, 0, 0);
        dbgout("winmm: DriverProc: DRV_LOAD %x, DRV_ENABLE %x, DRV_OPEN %x\n", r1, r2, n.drv_id);
        if (!r1) {
            dbgout("winmm: %s refused DRV_LOAD\n", n.file);
            return 0;
        }
    }
    side_setup(&out, "wodMessage");
    if (!out.msg)
        return 0;
    side_setup(&in, "widMessage");
    if (!in.msg)
        drv16_drv.rec_start = NULL;
    card.max_ch = out.caps_ch >= 2 ? 2 : 1;
    card.mix_steps = 32;
    card.vol_master = card.vol_wave = card.vol_midi = card.vol_cd = card.vol_line = 0xFFFFFFFFu;
    card.mute = 0;
    return 1;
}

/* ------------------------------------------------------------- streams */

static int side_query(struct side *s, const struct pcm *f, u32 flags)
{
    if (!s->msg)
        return MMSYSERR_NOTSUPPORTED;
    u32 frame = pcm_frame(f);
    n.wf.wFormatTag = WAVE_FORMAT_PCM;
    n.wf.nChannels = (WORD)f->ch;
    n.wf.nSamplesPerSec = f->rate;
    n.wf.nAvgBytesPerSec = f->rate * frame;
    n.wf.nBlockAlign = (WORD)frame;
    n.wf.wBitsPerSample = (WORD)f->bits;
    n.wf.cbSize = 0;
    memset(&n.od, 0, sizeof n.od);
    n.od.hwave = 1;
    n.od.format = n.fmt;
    n.od.devnode = n.devnode;
    u32 user = 0;                       /* a query must not touch an open stream's */
    u32 user_p = w_map(&user, 4);
    u16 a[8] = { s->dev, (u16)(W_OPEN + s->base), HI(user_p), LO(user_p), HI(n.odp), LO(n.odp), HI(flags), LO(flags) };
    /* W_OPEN's dwUser is where the driver puts its instance data */
    u32 r = w_call(s->msg, a, 8, NULL);
    w_unmap(user_p);
    if (!(flags & WAVE_FORMAT_QUERY) && !(u16)r)
        s->user = user;
    return (int)(u16)r;
}

static int drv16_supports(const struct pcm *f) { return side_query(&out, f, WAVE_FORMAT_QUERY) == 0; }
static int drv16_rec_supports(const struct pcm *f) { return side_query(&in, f, WAVE_FORMAT_QUERY) == 0; }

static u32 gain(int right)
{
    if (card.mute & 3)
        return 0;
    u32 m = right ? card.vol_master >> 16 : card.vol_master & 0xFFFF;
    u32 w = right ? card.vol_wave >> 16 : card.vol_wave & 0xFFFF;
    return m == 0xFFFF && w == 0xFFFF ? 65536 : m * w / 0xFFFF;
}

/* n bytes of the ring at src into a header's buffer, the volume applied */
static void copy_scaled(u8 *d, const u8 *src, u32 nb)
{
    u32 l = gain(0), r = card.hw.ch == 2 ? gain(1) : l;
    if (l == 65536 && r == 65536) {
        memcpy(d, src, nb);
        return;
    }
    if (card.hw.bits == 16) {
        const short *s = (const short *)src;
        short *o = (short *)d;
        for (u32 i = 0; i < nb / 2; i++)
            o[i] = (short)(s[i] * (int)((card.hw.ch == 2 && (i & 1)) ? r : l) >> 16);
    } else {
        for (u32 i = 0; i < nb; i++)
            d[i] = (u8)(((int)src[i] - 128) * (int)((card.hw.ch == 2 && (i & 1)) ? r : l) / 65536 + 128);
    }
}

static int send_piece(struct side *s)
{
    u32 k = s->head % NQ, nb = s->size - s->next < s->piece ? s->size - s->next : s->piece;
    if (s->size - s->next - nb < s->piece / 2)
        nb = s->size - s->next;         /* no small piece at the end of the ring */
    if (nb > PIECE_MAX)
        nb = PIECE_MAX;
    struct hdr16 *h = &s->h[k];
    u32 keep = h->flags & WHDR_PREPARED;
    if (s->base == 0)
        copy_scaled(s->buf[k], s->ring + s->next, nb);
    h->data = s->bp[k];
    h->len = nb;
    h->recorded = 0;
    h->user = s->next;                  /* where the piece belongs in the ring */
    h->flags = keep;
    h->loops = 0;
    h->next = 0;
    if (!keep) {
        u32 r = msg(s, W_PREPARE, s->hp[k], sizeof *h);
        if (r == MMSYSERR_NOTSUPPORTED || r == 0)
            h->flags |= WHDR_PREPARED;  /* MMSYSTEM prepares when the driver does not */
    }
    h->flags &= ~WHDR_DONE;
    u32 r = msg(s, s->base ? WIDM_ADDBUFFER_ - IN_OFS : WODM_WRITE_, s->hp[k], sizeof *h);
    if (r) {
        dbgout("winmm: native driver refused a buffer: %u (user %x hdr %x data %x len %u fl %x)\n", r, s->user, s->hp[k], h->data, h->len, h->flags);
        return 0;
    }
    s->next = (s->next + nb) % s->size;
    s->head++;
    return 1;
}

static void service(struct side *s, DWORD owner)
{
    if (!s->open || owner != me())
        return;
    while (s->tail != s->head) {
        struct hdr16 *h = &s->h[s->tail % NQ];
        if (!(h->flags & WHDR_DONE))
            break;
        if (s->base) {                  /* recorded: into rec.ring where it belongs */
            u32 got = h->recorded < h->len ? h->recorded : h->len;
            memcpy(s->ring + h->user, s->buf[s->tail % NQ], got);
            s->done = (h->user + h->len) % s->size;
        }
        s->tail++;
    }
    while (s->head - s->tail < NQ && send_piece(s))
        ;
}

static int side_open(struct side *s, const struct pcm *f, u8 *ring, u32 size)
{
    int r = side_query(s, f, 0);        /* CALLBACK_NULL */
    if (r) {
        dbgout("winmm: native driver refused %u Hz %u bits %u channels: %u\n", f->rate, f->bits, f->ch, r);
        return r;
    }
    u32 frame = pcm_frame(f);
    s->ring = ring;
    s->size = size;
    s->piece = f->rate * frame / (1000 / PIECE_MS) / frame * frame;
    if (s->piece > PIECE_MAX / frame * frame)
        s->piece = PIECE_MAX / frame * frame;
    if (s->piece > size / 8 / frame * frame)
        s->piece = size / 8 / frame * frame;
    s->next = s->done = s->head = s->tail = 0;
    for (int i = 0; i < NQ; i++)
        s->h[i].flags = 0;
    s->open = 1;
    return 0;
}

static void side_close(struct side *s)
{
    if (!s->open)
        return;
    msg(s, W_RESET, 0, 0);
    for (int i = 0; i < NQ; i++)
        if (s->h[i].flags & WHDR_PREPARED) {
            msg(s, W_UNPREPARE, s->hp[i], sizeof s->h[i]);
            s->h[i].flags = 0;
        }
    msg(s, W_CLOSE, 0, 0);
    s->open = 0;
}

/* A driver may let the chip finish its block after WODM_PAUSE (SB16
 * does): the position stays where the pause came, as the caller expects */
static u32 paused_at;
static u8 paused;
static u32 side_pos(struct side *s);

static int drv16_start(const struct pcm *f)
{
    int r = side_open(&out, f, card.ring, card.ring_size);
    if (r)
        return r;
    paused = 0;                         /* the pump sends the first pieces, with the data */
    return MMSYSERR_NOERROR;
}

/* what was written is played to its end before the device closes */
static void drv16_stop(void)
{
    u32 t0 = now_ms();
    while (out.open && !card.paused && out.tail != out.head && now_ms() - t0 < 300) {
        struct hdr16 *h = &out.h[out.tail % NQ];
        if (h->flags & WHDR_DONE)
            out.tail++;
        else
            delay_ms(1);
    }
    side_close(&out);
}


static void drv16_pause(int on)
{
    if (!out.open)
        return;
    if (on)
        paused_at = side_pos(&out);
    paused = (u8)on;
    msg(&out, on ? WODM_PAUSE_ : WODM_RESTART_, 0, 0);
}

/* where the card plays in the ring: the driver's byte count (the pieces
 * go out back to back from the ring's start), else the oldest piece out */
static u32 side_pos(struct side *s)
{
    n.mmt.type = TIME_BYTES;
    if (!msg(s, W_GETPOS, n.mmtp, sizeof n.mmt) && n.mmt.type == TIME_BYTES)
        return n.mmt.val % s->size;
    return s->tail != s->head ? s->h[s->tail % NQ].user : s->next;
}

static u32 drv16_pos(void)
{
    service(&out, card.owner);
    return paused ? paused_at : side_pos(&out);
}

static int drv16_rec_start(const struct pcm *f)
{
    int r = side_open(&in, f, rec.ring, rec.ring_size);
    if (r)
        return r;
    service(&in, rec.owner);
    msg(&in, WIDM_START_ - IN_OFS, 0, 0);
    return MMSYSERR_NOERROR;
}

static void drv16_rec_stop(void)
{
    if (in.open)
        msg(&in, WIDM_STOP_ - IN_OFS, 0, 0);
    side_close(&in);
}

static u32 drv16_rec_pos(void)
{
    service(&in, rec.owner);
    return in.done;
}

struct drv drv16_drv = {
    "native", drv16_probe, drv16_supports, drv16_start, drv16_stop, drv16_pause, drv16_pos, NULL, NULL,
    drv16_rec_supports, drv16_rec_start, drv16_rec_stop, drv16_rec_pos, NULL, 0,
};

/* The DPMI client ends (W32RUN exits): the driver's code goes with it,
 * while its VxD stays. The devices close, and the driver is told it is
 * done, as on shutdown, so the VxD no longer calls it back. */
void drv16_unload(void)
{
    if (!n.hmod)
        return;
    side_close(&out);
    side_close(&in);
    msg(&out, DRVM_EXIT, 0, n.devnode);
    msg(&in, DRVM_EXIT, 0, n.devnode);
    out.msg = in.msg = 0;
    if (n.dproc) {
        call_proc(DRV_CLOSE, 0, 0);
        call_proc(DRV_DISABLE, 0, 0);
        call_proc(DRV_FREE, 0, 0);
    }
    n.hmod = 0;
}
