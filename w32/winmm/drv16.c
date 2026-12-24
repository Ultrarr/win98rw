/* Native Windows 98 sound drivers: the 16-bit MMSYSTEM installable
 * drivers (.DRV) that a Windows 98 sound card INF installs next to its
 * VxD. W16HOST.DLL loads the driver; WINMM talks to it the way MMSYSTEM
 * does: DriverProc for the driver's life (DRV_LOAD, DRV_ENABLE, DRV_OPEN)
 * and its wodMessage / widMessage entry points for the devices, with
 * 16-bit wave headers. Specification: docs/cleanroom/mmsystem-drivers.md.
 *
 * A DirectSound HAL can play its own primary (drv16_open_primary).
 * The wave path presents a chip that plays playing.ring over and over
 * (card.c), as with the WDM backend (wdm.c): the ring is cut into pieces
 * of about 20 ms; each piece is copied (with the mixer's volume applied)
 * into a wave header of our own and written to the driver, up to NQ of
 * them ahead of the hardware. A header the driver marks WHDR_DONE is
 * written again with the next piece. The "chip's position" is the end of
 * what was handed over (what is written into the ring behind it would
 * never be heard); WODM_GETPOS says how much of that was played
 * (drv16_ahead), and stays where a pause found it. A header may come back
 * long before it is heard: EAPCI95.DRV copies into four blocks of 62 ms.
 * For waveOut only data is handed over: with none left the driver runs
 * dry, as under Windows 98, and the next sound does not wait behind
 * silence. DirectSound's ring plays all the time.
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
 * CONFIGMG gives its handle (vendor API 448h); a node whose driver did not
 * start (449h) has no devices. W98RW_DRV16=FILE.DRV picks a driver by hand
 * (also one without a device node: then the node is 0). The first card
 * with a wave driver plays; the MIDI drivers of every card are hosted, so
 * an AdLib or an MPU-401 next to it (or alone) gives its MIDI devices.
 *
 * The driver stays loaded until WINMM is unloaded (process end):
 * drv16_unload closes the devices and sends DRVM_EXIT, DRV_CLOSE,
 * DRV_DISABLE and DRV_FREE, so its VxD stops calling back into the ended
 * program.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../lib/ahead.h"
#include "../../common/vendor/devices.h"
#include "../../common/vendor/drivers.h"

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

#define NQ 8                            /* headers at the driver for waveOut: EAPCI95.DRV needs 250 ms at once */
#define NQ_FEW 4                        /* for recording, and while DirectSound mixes */
#define PIECE_MS 20                     /* the same: a new sound waits for them */
#define PIECE_WAVE_MS 40                /* for waveOut, and DirectSound on a driver that holds blocks (side.holds) */
#define PIECE_MAX 4096
#define PIECE_WAVE_MAX 7680             /* 40 ms at 48 kHz, 16-bit stereo */
#define ASK_MS 2                        /* WODM_GETPOS no more often (EAPCI.VXD stops the card's DMA for it) */
#define SHORT_MS 20                     /* the program wrote nothing for so long: its last short piece must not
                                         * wait, ES1688.DRV fills blocks of 125 ms up to 250 ms ahead */
#define STUCK_MS 100                    /* no header out and the count still: all is played */

struct side {
    struct stream *st;
    segptr msg;                         /* wodMessage / widMessage */
    u16 base;                           /* 0 for out, IN_OFS for in */
    u16 dev;                            /* the device number in the driver */
    u32 user;                           /* the driver's instance data from W_OPEN */
    u8 open;
    u32 piece;
    u32 next;                           /* ring offset of the next piece */
    u32 done;                           /* recording: ring offset up to which data came */
    u32 head, tail;                     /* headers written and finished */
    u32 rate, frame;
    u32 sent;                           /* bytes handed over since the open */
    u32 from;                           /* sent when the driver's byte count was 0 */
    u32 raw_from;                       /* the same, by the count before the card started (again) */
    u32 heard;                          /* bytes played, by the driver's count */
    u32 count, count_ms;                /* that count and when it last moved */
    u32 written, written_ms;            /* card.written and when it last grew */
    u32 asked_ms;                       /* when the driver was asked for it, 0: not since the open */
    u8 holds;                           /* headers come back before they are played */
    struct hdr16 h[NQ];
    u8 *buf;                            /* a piece for each header */
    u32 nq, piece_max;
    segptr hp[NQ], bp[NQ];              /* their 16:16 addresses */
    u16 caps_ch;
};

/* a loaded driver */
struct mod16 {
    u16 hmod;
    u32 devnode;                        /* of its card */
    segptr dproc, mod, mxd, mid;        /* DriverProc and the entry points it has */
    u32 drv_id;                         /* DRV_OPEN's answer */
    char alias[40];                     /* file<NNNN>, the devices' name in MediaResources */
    segptr aliasp;
};

static struct {
    char file[80];                      /* the driver file */
    char key[48];                       /* MEDIA\NNNN, "" if picked by hand */
    char dev_id[200];                   /* the device node's id */
    struct mod16 m;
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
static u8 out_buf[NQ * PIECE_WAVE_MAX], in_buf[NQ_FEW * PIECE_MAX];
static struct side out = { .st = &playing, .base = 0, .buf = out_buf, .nq = NQ, .piece_max = PIECE_WAVE_MAX },
                   in = { .st = &rec, .base = IN_OFS, .buf = in_buf, .nq = NQ_FEW, .piece_max = PIECE_MAX };
static struct side *side_of(const struct stream *s) { return s->in ? &in : &out; }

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
 * PCI card and the kernel's own one both name the driver), 0 if there is
 * none or its VxD did not start it: Windows 98 then shows no device */
static u32 find_node(const char *drv, char *id, u32 len)
{
    char a[32], b[96], c[128], v[48];
    for (DWORD i = 0; sub(HKEY_LOCAL_MACHINE, "Enum", i, a, sizeof a); i++) {
        char key[160];
        snprintf_(key, sizeof key, "Enum\\%s", a);
        for (DWORD j = 0; sub(HKEY_LOCAL_MACHINE, key, j, b, sizeof b); j++) {
            char kb[160];
            snprintf_(kb, sizeof kb, "Enum\\%s\\%s", a, b);
            for (DWORD k = 0; sub(HKEY_LOCAL_MACHINE, kb, k, c, sizeof c); k++) {
                char kc[300];
                snprintf_(kc, sizeof kc, "%s\\%s", kb, c);
                if (!reg_str(HKEY_LOCAL_MACHINE, kc, "Driver", v, sizeof v) || stricmp_(v, drv))
                    continue;
                snprintf_(id, len, "%s\\%s\\%s", a, b, c);
                u32 dn = 0;
                if (vendor(W98RW_CM_LOCATE_DEVNODE, &dn, NULL, NULL, (u32)id) || !dn)
                    continue;
                u32 info[2 + 216 / 4], q = dn;  /* status, problem, CMCONFIG */
                if (vendor(W98RW_CM_NODE_INFO, &q, NULL, NULL, (u32)info) == 0 && info[1]) {
                    dbgout("winmm: %s has problem %u, no devices of it\n", id, info[1]);
                    continue;
                }
                return dn;
            }
        }
    }
    return 0;
}

static const char cls[] = "System\\CurrentControlSet\\Services\\Class\\MEDIA";

/* the first sound card in the registry with a 16-bit wave driver */
static int find_driver(void)
{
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
            n.m.devnode = find_node(n.key, n.dev_id, sizeof n.dev_id);
            if (!n.m.devnode) {
                dbgout("winmm: %s: no working device node of the kernel has the driver %s\n", drv, n.key);
                continue;
            }
            strncpy_(n.file, drv, sizeof n.file);
            return 1;
        }
    }
    n.key[0] = n.dev_id[0] = 0;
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

/* DriverProc(DWORD dwDriverId, HDRVR hDriver, UINT msg, LPARAM, LPARAM) */
static u32 mod_proc(struct mod16 *m, u16 msg, u32 l1, u32 l2)
{
    u16 a[8] = { HI(m->drv_id), LO(m->drv_id), m->hmod, msg, HI(l1), LO(l1), HI(l2), LO(l2) };
    return w_call(m->dproc, a, 8, NULL);
}

/* wodMessage and the like */
static u32 entry(segptr fn, u16 dev, u16 m, u32 user, u32 p1, u32 p2)
{
    u16 a[8] = { dev, m, HI(user), LO(user), HI(p1), LO(p1), HI(p2), LO(p2) };
    return w_call(fn, a, 8, NULL);
}

static u32 msg(struct side *s, u16 m, u32 p1, u32 p2)
{
    return s->msg ? entry(s->msg, s->dev, (u16)(m + s->base), s->user, p1, p2) : MMSYSERR_NOTSUPPORTED;
}

/* Turns an entry point on and asks how many devices it has. A Plug and
 * Play driver sets its device node up on DRVM_ENABLE and counts the
 * devices of that node (dwParam1). */
static u32 enable(segptr fn, struct mod16 *m, u16 getnumdevs)
{
    entry(fn, 0, DRVM_INIT, 0, 0, m->devnode);
    entry(fn, 0, DRVM_ENABLE_, 0, 0, m->devnode);
    u32 num = (u16)entry(fn, 0, getnumdevs, 0, m->devnode, m->aliasp);
    return num ? num : (u16)entry(fn, 0, getnumdevs, 0, 0, 0);
}

/* the caps of a device, size bytes at to (p in 16:16); 0: they are there */
static u32 dev_caps(segptr fn, u32 devnode, u32 dev, u16 getdevcaps, void *to, segptr p, u32 size)
{
    memset(to, 0, size);
    n.cx.size = size;
    n.cx.caps = p;
    u32 r = devnode ? entry(fn, (u16)dev, getdevcaps, 0, n.cxp, devnode) : 1;
    return r ? entry(fn, (u16)dev, getdevcaps, 0, p, size) : 0;     /* not Plug and Play: caps, size */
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
           !init(GetEnvironmentVariableA("W98RW_W16TRACE", tr, sizeof tr) == 1 && tr[0] == '1');
}

static void side_setup(struct side *s, const char *name)
{
    s->msg = w_proc(n.m.hmod, name);
    if (!s->msg)
        return;
    u32 num = enable(s->msg, &n.m, (u16)(W_GETNUMDEVS + s->base));
    dbgout("winmm: %s, %u devices\n", name, num);
    if (!num || num > 16) {
        s->msg = 0;
        return;
    }
    u32 r = dev_caps(s->msg, n.m.devnode, s->dev, (u16)(W_GETDEVCAPS + s->base), &n.caps, n.capsp, sizeof n.caps);
    n.caps.name[31] = 0;
    dbgout("winmm: %s caps %u: \"%s\" formats %x, %u channels\n", name, r, n.caps.name, n.caps.formats,
           n.caps.channels);
    s->caps_ch = n.caps.channels;
    if (s == &out && n.caps.name[0])
        strncpy_(card.name, n.caps.name, sizeof card.name);
    if (n.caps.name[0])                 /* the driver's names of its devices, as SE shows them */
        strncpy_(s == &out ? card.out_name : card.in_name, n.caps.name, sizeof card.in_name);
    if (s == &out) {
        card.mid = n.caps.mid;
        card.pid_wave = n.caps.pid;
    }
    for (u32 i = 0; i < s->nq; i++) {
        s->hp[i] = w_map(&s->h[i], sizeof s->h[i]);
        s->bp[i] = w_map(s->buf + i * s->piece_max, s->piece_max);
    }
}

/* a driver file: the system folder, then SYSTEM next to WINMM.DLL (the
 * test disks), then as given */
static u16 load_drv(const char *file, u32 devnode)
{
    char path[MAX_PATH];
    u16 h = 0;
    for (int i = 0; i < 3 && !h; i++) {
        if (i == 0 && !has_dir(file)) {
            UINT l = GetSystemDirectoryA(path, sizeof path - 16);
            snprintf_(path + l, sizeof path - l, "\\%s", file);
        } else if (i == 1 && !has_dir(file)) {
            DWORD l = GetModuleFileNameA(GetModuleHandleA("WINMM.DLL"), path, sizeof path - 24);
            while (l && path[l - 1] != '\\')
                l--;
            snprintf_(path + l, sizeof path - l, "SYSTEM\\%s", file);
        } else if (i == 2)
            strncpy_(path, file, sizeof path);
        else
            continue;
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
            continue;
        dbgout("winmm: native driver %s, device node %x\n", path, devnode);
        h = w_load(path);
        break;                          /* the file is there: once, even if it fails */
    }
    return h;
}


/* A Plug and Play driver's name for its devices in MediaResources, as
 * SE's GETNUMDEVS passes it in dwParam2: the driver file in lower case and
 * the class instance, "sb16snd.drv<0010>" for MEDIA\0010 (key, "" if
 * the driver was picked by hand); 16:16 */
static segptr alias_of(const char *file, const char *key, char *buf, u32 len)
{
    const char *b = file;
    for (const char *p = file; *p; p++)
        if (*p == '\\' || *p == ':')
            b = p + 1;
    snprintf_(buf, len, "%s<%s>", b, key[0] ? key + 6 : "0000");
    for (char *p = buf; *p; p++)
        if (*p >= 'A' && *p <= 'Z')
            *p += 32;
    return w_map(buf, len);
}

/* DRV_LOAD to DRV_OPEN, once m->hmod is loaded; 0: it is not, or refused */
static int drv_open(struct mod16 *m, const char *file, const char *key)
{
    if (!m->hmod) {
        dbgout("winmm: %s did not load\n", file);
        return 0;
    }
    m->aliasp = alias_of(file, key, m->alias, sizeof m->alias);
    m->dproc = w_proc(m->hmod, "DriverProc");
    if (!m->dproc)
        return 1;
    if (!mod_proc(m, DRV_LOAD, 0, 0)) {
        dbgout("winmm: %s refused DRV_LOAD\n", file);
        return 0;
    }
    mod_proc(m, DRV_ENABLE, 0, 0);
    m->drv_id = mod_proc(m, DRV_OPEN, 0, m->devnode);
    return 1;
}

static void drv_close(struct mod16 *m)
{
    if (!m->dproc)
        return;
    mod_proc(m, DRV_CLOSE, 0, 0);
    mod_proc(m, DRV_DISABLE, 0, 0);
    mod_proc(m, DRV_FREE, 0, 0);
}

static int host_ready(void);
static void more_setup(void);

/* what the probe will read, into the disk cache (card_ahead) */
void drv16_files_ahead(void)
{
    char file[80], path[MAX_PATH];
    if (!reg_init() || (!env_get("W98RW_DRV16", file, sizeof file) && !find_driver()))
        return;
    if (!file[0])
        strncpy_(file, n.file, sizeof file);
    load_ahead(1, "W16HOST.DLL");
    UINT l = has_dir(file) ? 0 : GetSystemDirectoryA(path, sizeof path - sizeof file - 1);
    snprintf_(path + l, sizeof path - l, l ? "\\%s" : "%s", file);
    file_ahead(1, path, 0, AHEAD_WHOLE);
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
    if (!host_ready())
        return 0;
    n.capsp = w_map(&n.caps, sizeof n.caps);
    n.mmtp = w_map(&n.mmt, sizeof n.mmt);
    n.fmt = w_map(&n.wf, sizeof n.wf);
    n.odp = w_map(&n.od, sizeof n.od);
    n.m.hmod = load_drv(n.file, n.m.devnode);
    if (!drv_open(&n.m, n.file, n.key))
        return 0;
    side_setup(&out, "wodMessage");
    if (!out.msg)
        return 0;
    side_setup(&in, "widMessage");
    drv16_drv.records = in.msg != 0;
    card.max_ch = out.caps_ch >= 2 ? 2 : 1;
    card.mix_steps = 32;
    memset(card.vol, 0xFF, sizeof card.vol);
    card.mute = 0;
    more_setup();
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
    n.od.devnode = n.m.devnode;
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

static int drv16_supports(const struct pcm *f, int input) { return !side_query(input ? &in : &out, f, WAVE_FORMAT_QUERY); }

static u8 hw_vol, hw_mute;              /* bit per line: the driver's mixer has the control */

static int send_piece(struct side *s)
{
    u32 k = s->head % s->nq, left = s->st->ring_size - s->next, nb = left < s->piece ? left : s->piece;
    if (left - nb < s->piece / 2)
        nb = left;                      /* no small piece at the end of the ring */
    if (nb > s->piece_max)
        nb = s->piece_max;
    if (s->base == 0 && !ext_pid) {     /* waveOut: only what was written */
        u32 data = (int)(card.written - s->sent) > 0 ? card.written - s->sent : 0;
        if (nb > data)
            nb = data;
        if (!nb || (nb < s->piece && nb < left && s->head - s->tail >= s->nq / 2 &&
                    now_ms() - s->written_ms < SHORT_MS))
            return 0;                   /* a short piece only when there is little out or no more comes */
    }
    struct hdr16 *h = &s->h[k];
    u32 keep = h->flags & WHDR_PREPARED;
    u8 *to = s->buf + k * s->piece_max;
    const u8 *from = s->st->ring + s->next;
    if (s->base == 0 && !card_scale(to, from, nb, hw_vol, hw_mute))
        memcpy(to, from, nb);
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
    s->next = (s->next + nb) % s->st->ring_size;
    s->sent += nb;
    s->head++;
    return 1;
}

/* A driver may let the chip finish its block after WODM_PAUSE (SB16
 * does): the position stays where the pause came, as the caller expects */
static u32 paused_at;
static u8 paused;

/* WODM_GETPOS in whole frames; 0: the driver does not count bytes */
static int get_count(struct side *s, u32 *c)
{
    n.mmt.type = TIME_BYTES;
    if (msg(s, W_GETPOS, n.mmtp, sizeof n.mmt) || n.mmt.type != TIME_BYTES)
        return 0;
    *c = n.mmt.val / s->frame * s->frame;
    return 1;
}

/* The count now stands for h bytes played: it may have run on while there
 * was nothing to play, and SB16SND.DRV's starts most of a block ahead */
static void count_from(struct side *s, u32 h)
{
    u32 c;
    s->count_ms = s->asked_ms = now_ms();
    if (get_count(s, &c)) {
        s->count = c;
        s->from = h - c;
    }
}

/* The bytes the card played of what was handed over. The driver's count
 * may be inside a frame (EAPCI95.DRV: 1 too many), may run on through a gap
 * and may stop a little short of the end. Without a count, the oldest
 * header still out tells. */
static u32 side_heard(struct side *s)
{
    if (paused)
        return paused_at;
    u32 h, c, t = now_ms();
    if (s->asked_ms && t - s->asked_ms < ASK_MS)
        return s->heard;
    s->asked_ms = t;
    if (get_count(s, &c)) {
        if (c != s->count) {
            s->count = c;
            s->count_ms = t;
        }
        h = s->from + c;
        if (s->tail == s->head && ((int)(s->raw_from + c - s->sent) >= 0 || t - s->count_ms >= STUCK_MS))
            h = s->sent;
    } else {
        h = s->sent;
        for (u32 i = s->tail; i != s->head; i++)
            h -= s->h[i % s->nq].len;
    }
    if ((int)(h - s->sent) >= 0)        /* the last header is played when it is back */
        h = s->tail == s->head ? s->sent : s->sent - s->frame;
    if ((int)(h - s->heard) > 0)
        s->heard = h;
    return s->heard;
}

/* ms of sound in whole frames, no more than the buffer and an eighth of
 * the ring */
static u32 piece_of(struct side *s, u32 ms)
{
    u32 b = s->rate * ms / 1000 * s->frame, max = s->st->ring_size / 8;
    if (max > s->piece_max)
        max = s->piece_max;
    return b < max ? b : max / s->frame * s->frame;
}

static void service(struct side *s)
{
    if (!s->open || s->st->owner != me())
        return;
    while (s->tail != s->head) {
        struct hdr16 *h = &s->h[s->tail % s->nq];
        if (!(h->flags & WHDR_DONE))
            break;
        if (s->base) {                  /* recorded: into rec.ring where it belongs */
            u32 got = h->recorded < h->len ? h->recorded : h->len;
            memcpy(s->st->ring + h->user, s->buf + s->tail % s->nq * s->piece_max, got);
            s->done = (h->user + h->len) % s->st->ring_size;
        }
        s->tail++;
    }
    if (s->base) {
        while (s->head - s->tail < s->nq && send_piece(s))
            ;
        return;
    }
    u32 h = side_heard(s), back = s->sent;
    for (u32 i = s->tail; i != s->head; i++)
        back -= s->h[i % s->nq].len;
    if ((int)(back - h) > (int)s->piece)
        s->holds = 1;                   /* less than all its blocks leaves gaps */
    if (card.written != s->written) {
        s->written = card.written;
        s->written_ms = now_ms();
    }
    int few = ext_pid && !s->holds;
    u32 nq = few ? NQ_FEW : s->nq;
    s->piece = piece_of(s, few ? PIECE_MS : PIECE_WAVE_MS);
    /* a driver may start its card with the first header and fill its blocks
     * from what it has by then: paused, it has all of them */
    int dry = h == s->sent && !paused;
    int hold = dry && (ext_pid || (int)(card.written - s->sent) > (int)s->piece);
    if (hold)
        msg(s, WODM_PAUSE_, 0, 0);
    while (s->head - s->tail < nq && s->sent - h < nq * s->piece && send_piece(s))
        ;
    if (hold)
        msg(s, WODM_RESTART_, 0, 0);
    if (dry && s->sent != h) {
        s->raw_from = h - s->count;
        count_from(s, h);
    }
}

static int side_open(struct side *s)
{
    const struct pcm *f = &s->st->hw;
    int r = side_query(s, f, 0);        /* CALLBACK_NULL */
    if (r) {
        dbgout("winmm: native driver refused %u Hz %u bits %u channels: %u\n", f->rate, f->bits, f->ch, r);
        return r;
    }
    u32 frame = pcm_frame(f);
    s->rate = f->rate;
    s->frame = frame;
    s->piece = piece_of(s, PIECE_MS);
    s->next = s->done = s->head = s->tail = 0;
    s->sent = s->from = s->raw_from = s->heard = s->count = s->written = 0;
    s->count_ms = s->written_ms = now_ms();
    s->asked_ms = 0;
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

/* A DirectSound VxD supplies its own ring. Keep out.open clear so the
 * wave pump never queues headers on top of its DMA stream. */
u8 *drv16_primary;
static u32 ds_start_off, ds_start_ms, ds_rate;  /* the last Play of the primary */
static u8 ds_wave;                      /* the wave device is open for it */
static u8 ds_locks;                     /* the VxD may want Lock and Unlock round each write */

/* A driver that says DSDDESC_DOMMSYSTEMOPEN takes the card, and one with
 * DSDDESC_DOMMSYSTEMSETFORMAT also the format, from a wave open with
 * WAVE_DIRECTSOUND: CWDAUDIX.VXD refuses IDsDriver::Open without it. */
#define WAVE_DIRECTSOUND_ 0x80
#define DSDDESC_DOMMSYSTEMOPEN 1
#define DSDDESC_DOMMSYSTEMSETFORMAT 2
#define DSDDESC_DONTNEEDPRIMARYLOCK 8

static void close_ds_wave(void)
{
    if (ds_wave)
        msg(&out, W_CLOSE, 0, 0);
    ds_wave = 0;
}

static void ds_moves_from(u32 off, const struct pcm *f)
{
    ds_start_off = off;
    ds_start_ms = now_ms();
    ds_rate = f->rate * pcm_frame(f);
}

/* The VxD's play position, off as it says. CTPCI9X.VXD (Creative PCI128)
 * goes on with the position of the last sound for the first 10 ms, and
 * steps back by up to 1 ms at its first interrupt. Either would count as
 * once round the ring, so the position waits at the last good one. */
#define DS_START_MS 30
#define DS_AHEAD_MS 12                  /* a new sound's position may start this far on */
static u32 ds_settled(u32 off)
{
    u32 r = playing.ring_size, t = now_ms() - ds_start_ms;
    if (t < DS_START_MS && (off + r - ds_start_off) % r > ds_rate / 1000 * (t + DS_AHEAD_MS))
        return playing.last_off;
    if ((off + r - playing.last_off) % r > r - r / 32)
        return playing.last_off;
    return off;
}

static int ds_open(const struct pcm *f)
{
    u32 b = W98RW_DS_OPEN, c = n.m.devnode, d = f->rate;
    if (vendor(W98RW_DS_PRIMARY, &b, &c, &d, (u32)f->bits << 16 | f->ch))
        return 0;
    drv16_primary = (u8 *)b;
    playing.ring_size = c;
    paused = 0;
    ds_moves_from(0, f);
    return 1;
}

int drv16_open_primary(const struct pcm *f)
{
    u32 b = W98RW_DS_FLAGS, c = n.m.devnode;
    if (!c || out.dev || vendor(W98RW_DS_PRIMARY, &b, &c, NULL, 0))
        return 0;
    ds_locks = !(b & DSDDESC_DONTNEEDPRIMARYLOCK);
    /* ES1688.VXD says DSDDESC_DOMMSYSTEMOPEN but plays without the wave
     * device, which does not work on its card in 86Box */
    if (!(b & DSDDESC_DOMMSYSTEMSETFORMAT) && ds_open(f))
        return 1;
    if (!(b & (DSDDESC_DOMMSYSTEMOPEN | DSDDESC_DOMMSYSTEMSETFORMAT)))
        return 0;
    int r = side_query(&out, f, WAVE_DIRECTSOUND_);
    if (r)
        dbgout("winmm: native driver refused a wave open for DirectSound: %u\n", r);
    ds_wave = !r;
    if (ds_open(f))
        return 1;
    close_ds_wave();
    return 0;
}

/* DirectSound is about to write nb bytes from off into the primary;
 * nothing to do for most drivers */
int drv16_lock_primary(u32 off, u32 nb)
{
    u32 b = W98RW_DS_LOCK, c = off, d = nb;
    if (!drv16_primary || !ds_locks || vendor(W98RW_DS_PRIMARY, &b, &c, &d, 0))
        return 0;
    ds_locks = c != 0;
    return b != 0;
}

void drv16_unlock_primary(void)
{
    u32 b = W98RW_DS_UNLOCK;
    if (drv16_primary && ds_locks)
        vendor(W98RW_DS_PRIMARY, &b, NULL, NULL, 0);
}

static int drv16_start(struct stream *st)
{
    struct side *s = side_of(st);
    int r = side_open(s);
    if (r)
        return r;
    if (st->in) {
        service(s);
        msg(s, WIDM_START_ - IN_OFS, 0, 0);
    } else {
        paused = 0;                     /* the pump sends the first pieces, with the data */
    }
    return MMSYSERR_NOERROR;
}

/* what was written is played to its end before the device closes */
static void drv16_stop(struct stream *st)
{
    if (st->in) {
        if (in.open)
            msg(&in, WIDM_STOP_ - IN_OFS, 0, 0);
        side_close(&in);
        return;
    }
    if (drv16_primary) {
        u32 b = W98RW_DS_CLOSE;
        vendor(W98RW_DS_PRIMARY, &b, NULL, NULL, 0);
        close_ds_wave();
        drv16_primary = NULL;
        return;
    }
    u32 t0 = now_ms();
    u32 end = (int)(card.written - out.sent) < 0 ? card.written : out.sent;
    while (out.open && !card.paused && now_ms() - t0 < 300 && (int)(side_heard(&out) - end) < 0) {
        while (out.tail != out.head && out.h[out.tail % NQ].flags & WHDR_DONE)
            out.tail++;
        delay_ms(1);
    }
    side_close(&out);
}

static void drv16_pause(int on)
{
    if (drv16_primary) {
        u32 b = on ? W98RW_DS_PAUSE : W98RW_DS_RESUME;
        if (!vendor(W98RW_DS_PRIMARY, &b, NULL, NULL, 0)) {
            paused = (u8)on;
            if (!on)
                ds_moves_from(playing.last_off, &playing.hw);
        }
        return;
    }
    if (!out.open)
        return;
    out.asked_ms = 0;
    if (on)
        paused_at = side_heard(&out);
    paused = (u8)on;
    msg(&out, on ? WODM_PAUSE_ : WODM_RESTART_, 0, 0);
    out.count_ms = now_ms();
}

static u32 drv16_pos(struct stream *st)
{
    if (st->in) {
        service(&in);
        return in.done;
    }
    if (drv16_primary) {
        u32 b = W98RW_DS_POSITION;
        if (paused || vendor(W98RW_DS_PRIMARY, &b, NULL, NULL, 0))
            return playing.last_off;
        return ds_settled(b);
    }
    service(&out);
    return out.next;
}

/* what the driver was given and the card has not played */
static u32 drv16_ahead(void)
{
    if (drv16_primary || !out.open || playing.owner != me())
        return 0;
    return out.sent - side_heard(&out);
}

/* waveOutReset: what the driver still holds is dropped too */
static void drv16_reset(void)
{
    if (drv16_primary || !out.open)
        return;
    msg(&out, W_RESET, 0, 0);
    while (out.tail != out.head && out.h[out.tail % NQ].flags & WHDR_DONE)
        out.tail++;
    out.from = out.raw_from = out.heard = out.sent;    /* its count starts again from 0 */
    out.count = 0;
    out.count_ms = now_ms();
}

/* ------------------------------------------- MIDI out and the mixer */

/* The same driver, other 16-bit drivers of the card (the key's
 * Drivers\midi and Drivers\mixer, as Windows 98 lists them; or
 * W98RW_DRV16MORE=FILE.DRV by hand) and the MIDI drivers of the other
 * cards (each with its own card's device node), have modMessage for MIDI output
 * devices and mxdMessage for the mixer. WINMM's midiOut functions play
 * on those devices (midi.c, kind K_N16), and the mixer lines WINMM
 * shows (mixer.c: master, wave, MIDI, CD, line) are set through the
 * driver's mixer controls of the same lines when it has them. */
#define M_GETNUMDEVS 1                  /* MODM_; MIDM_ are 52 more */
#define M_GETDEVCAPS 2
#define M_OPEN 3
#define M_CLOSE 4
#define M_PREPARE 5
#define M_UNPREPARE 6
#define MODM_DATA 7
#define MODM_LONGDATA 8
#define MODM_RESET 9
#define MODM_GETVOLUME 10
#define MODM_SETVOLUME 11
#define MIDM_OFS 52                     /* MIDM_x = MODM_x + 52 for the common ones */
#define MIDM_ADDBUFFER 59
#define MIDM_START 60
#define MIDM_STOP 61
#define MIDM_RESET 62
#define MXDM_GETNUMDEVS 1
#define MXDM_OPEN 3
#define MXDM_CLOSE 4
#define MXDM_GETLINEINFO 5
#define MXDM_GETLINECONTROLS 6
#define MXDM_SETCONTROLDETAILS 8

struct __attribute__((packed)) mcaps16 {    /* MIDIOUTCAPS */
    u16 mid, pid, ver;
    char name[32];
    u16 tech, voices, notes, chmask;
    u32 support;
};
struct __attribute__((packed)) icaps16 {    /* MIDIINCAPS */
    u16 mid, pid, ver;
    char name[32];
    u32 support;
};
struct __attribute__((packed)) mopen16 {    /* MIDIOPENDESC */
    u16 hmidi;
    u32 callback, instance;
    u16 mapped_id;                      /* a WORD before dnDevNode, as in the wave one (SE) */
    u32 devnode, ids;
};
struct __attribute__((packed)) mhdr16 {     /* MIDIHDR (Windows 95) */
    segptr data;
    u32 len, recorded, user, flags;
    segptr next;
    u32 reserved, offset, reserved2[8];
};
struct __attribute__((packed)) xopen16 {    /* MIXEROPENDESC */
    u16 hmx;
    segptr reserved0;
    u32 callback, instance, devnode;
};
struct __attribute__((packed)) xline16 {    /* MIXERLINE */
    u32 size, dest, source, id, flags, user, type, chans, conns, ctls;
    char sname[16], name[64];
    u32 ttype, tdev;
    u16 tmid, tpid, tver;
    char tname[32];
};
struct __attribute__((packed)) xctl16 {     /* MIXERCONTROL */
    u32 size, id, type, flags, items;
    char sname[16], name[64];
    int min, max;
    u32 bounds[4], metrics[6];
};
struct __attribute__((packed)) xlc16 {      /* MIXERLINECONTROLS */
    u32 size, line, type, n, cb;
    segptr ctl;
};
struct __attribute__((packed)) xcd16 {      /* MIXERCONTROLDETAILS */
    u32 size, id, chans, items, cb;
    segptr details;
};

#define NMOD 8
#define NMDEV 4                         /* midi.c has room for as many kinds */
static struct mod16 mods[NMOD];
static struct mod16 *midi_now;          /* whose MIDI devices are being set up */
static u8 nmods, midi_tried;
#define NIDV 2
struct mdev {
    struct mod16 *m;
    segptr fn;                          /* modMessage or midMessage */
    u16 ofs;                            /* 0 or MIDM_OFS */
    u16 dev;                            /* the device number in the driver */
    u32 user;                           /* the driver's instance data */
    u8 open;
    union mcaps {
        struct mcaps16 o;
        struct icaps16 i;
    } c;
};
static struct mdev mdv[NMDEV], idv[NIDV];   /* output and input devices */
static u8 nmdv;
static u8 nidv;
static struct {
    struct mod16 *m;
    u32 user;
    int vol[5], mute[5];                /* control ids, -1 if none */
    int min[5], max[5];
    u8 chans[5];
    u32 set[5];
    u8 muted, fresh;
} mx;
static struct {                         /* 16-bit structures of ours */
    union mcaps c;
    struct mopen16 o;
    struct mhdr16 h;
    struct xopen16 xo;
    struct xline16 l;
    struct xctl16 ctl;
    struct xlc16 lc;
    struct xcd16 cd;
    u32 v[2], user;
} b16;
static segptr b16p;
static u32 WINAPI n16_driver_id(int input, u32 dev, u16 *id);
#define P16(f) (b16p + (u32)((u8 *)&b16.f - (u8 *)&b16))

/* a further driver, of the card with this driver key and device node:
 * loaded and opened like the first */
static void more_load(const char *file, const char *key, u32 devnode)
{
    if (nmods >= NMOD || (n.m.hmod && !stricmp_(file, n.file)))
        return;
    u16 h = load_drv(file, devnode);
    for (int i = 0; i < nmods; i++)
        if (mods[i].hmod == h)
            return;
    struct mod16 *m = &mods[nmods];
    m->hmod = h;
    m->devnode = devnode;
    if (!drv_open(m, file, key))
        return;
    nmods++;
}

static void more_from_key(const char *card_key, u32 devnode, const char *type)
{
    char key[160], file[64], path[200], drv[64];
    snprintf_(key, sizeof key, "System\\CurrentControlSet\\Services\\Class\\%s\\Drivers\\%s", card_key, type);
    for (DWORD j = 0; sub(HKEY_LOCAL_MACHINE, key, j, file, sizeof file); j++) {
        snprintf_(path, sizeof path, "%s\\%s", key, file);
        u32 l;
        if (reg_str(HKEY_LOCAL_MACHINE, path, "Driver", drv, sizeof drv) && (l = strlen(drv)) > 4 &&
            !stricmp_(drv + l - 4, ".drv"))
            more_load(drv, card_key, devnode);
    }
}

/* the MIDI drivers of the cards that the wave driver is not of: an AdLib
 * (MSOPL.DRV) or an MPU-401 (MSMPU401.DRV) is a card of its own */
static void other_cards(void)
{
    char num[16], key[160], file[64], id[200];
    for (DWORD i = 0; sub(HKEY_LOCAL_MACHINE, cls, i, num, sizeof num); i++) {
        snprintf_(key, sizeof key, "%s\\%s\\Drivers\\midi", cls, num);
        if (!sub(HKEY_LOCAL_MACHINE, key, 0, file, sizeof file))
            continue;
        snprintf_(key, sizeof key, "MEDIA\\%s", num);
        u32 dn = stricmp_(key, n.key) ? find_node(key, id, sizeof id) : 0;
        if (dn && host_ready())
            more_from_key(key, dn, "midi");
    }
}

/* W16HOST, and the 16:16 addresses of our structures for it */
static int host_ready(void)
{
    if (b16p)
        return 1;
    if (!w16_ready())
        return 0;
    n.cxp = w_map(&n.cx, sizeof n.cx);
    b16p = w_map(&b16, sizeof b16);
    void (WINAPI *hook)(void *) = (void *)GetProcAddress(GetModuleHandleA("W16HOST.DLL"), "W16_SetDriverIdHook");
    if (hook)
        hook(n16_driver_id);
    return 1;
}

/* the MIDI devices of a driver's modMessage (ofs 0) or midMessage */
static void midi_setup(struct mod16 *m, segptr fn, u16 ofs)
{
    struct mdev *list = ofs ? idv : mdv;
    u8 *count = ofs ? &nidv : &nmdv;
    u32 max = ofs ? NIDV : NMDEV, size = ofs ? sizeof b16.c.i : sizeof b16.c.o, at = 0;
    if (!fn)
        return;
    midi_now = m;
    u32 num = enable(fn, m, (u16)(M_GETNUMDEVS + ofs));
    for (u32 d = 0; d < num && d < 16 && *count < max; d++) {
        if (dev_caps(fn, m->devnode, d, (u16)(M_GETDEVCAPS + ofs), &b16.c, P16(c), size))
            continue;
        for (u32 i = (*count)++; i > at; i--)   /* the newest driver's devices come first, as in SE */
            list[i] = list[i - 1];
        struct mdev *v = &list[at++];
        *v = (struct mdev){ .m = m, .fn = fn, .ofs = ofs, .dev = (u16)d };
        memcpy(&v->c, &b16.c, size);
        v->c.o.name[31] = 0;
        dbgout("winmm: native MIDI %s %u: \"%s\"\n", ofs ? "input" : "device", at - 1, v->c.o.name);
    }
    midi_now = NULL;
}

/* a message to a MIDI device; m is the MODM_ one where MIDM_ has it too */
static u32 mmsg(struct mdev *v, u32 m, u32 p1, u32 p2) { return entry(v->fn, v->dev, (u16)m, v->user, p1, p2); }

/* opens it: hdev is the handle its callback gets */
static int midi_open(struct mdev *v, u32 hdev, segptr callback)
{
    memset(&b16.o, 0, sizeof b16.o);
    b16.o.hmidi = (u16)hdev;
    b16.o.callback = callback;
    b16.o.devnode = v->m->devnode;
    b16.user = 0;
    u32 r = (u16)entry(v->fn, v->dev, (u16)(M_OPEN + v->ofs), P16(user), P16(o), callback ? CALLBACK_FUNCTION : CALLBACK_NULL);
    if (!r) {
        v->user = b16.user;
        v->open = 1;
    }
    return (int)r;
}

/* midiOutMessage, midiInMessage: the driver's own messages (DRV_USER and
 * up) as they are, numbers only (no pointers are translated) */
static u32 midi_message(struct mdev *v, u32 m, u32 a, u32 b)
{
    return m < DRV_USER || m > 0xFFFF ? MMSYSERR_NOTSUPPORTED : mmsg(v, m, a, b);
}

/* DRV_QUERYDRIVERIDS from 16-bit code (W16HOST's midiOutMessage and
 * midiInMessage): the id of the VxD that drives the card of a device. A
 * driver asks about device 0 while it is enabled (SBFM.DRV,
 * MSMPU401.DRV): it is the newest, so that is its own card. MMSYSERR_* */
static u32 WINAPI n16_driver_id(int input, u32 dev, u16 *id)
{
    struct mod16 *m = midi_now ? (dev ? NULL : midi_now) : input ? (dev < nidv ? idv[dev].m : NULL) :
                      dev < nmdv ? mdv[dev].m : NULL;
    if (!m)
        return MMSYSERR_INVALHANDLE;    /* as SE answers */
    u32 b = m->devnode;
    if (!b || vendor(W98RW_CM_NODE_DRIVER, &b, NULL, NULL, 0))
        return MMSYSERR_NOTSUPPORTED;
    *id = (u16)b;
    return MMSYSERR_NOERROR;
}

/* the driver's control of type t on the line of component type ct */
static int mx_control(u32 line, u32 t, u32 i)
{
    memset(&b16.lc, 0, sizeof b16.lc);
    memset(&b16.ctl, 0, sizeof b16.ctl);
    b16.lc.size = sizeof b16.lc;
    b16.lc.line = line;
    b16.lc.type = t;
    b16.lc.n = 1;
    b16.lc.cb = sizeof b16.ctl;
    b16.lc.ctl = P16(ctl);
    b16.ctl.size = sizeof b16.ctl;
    if (entry(mx.m->mxd, 0, MXDM_GETLINECONTROLS, mx.user, P16(lc), MIXER_GETLINECONTROLSF_ONEBYTYPE))
        return -1;
    if (t == MIXERCONTROL_CONTROLTYPE_VOLUME) {
        mx.min[i] = b16.ctl.min;
        mx.max[i] = b16.ctl.max > b16.ctl.min ? b16.ctl.max : 0xFFFF;
    }
    return (int)b16.ctl.id;
}

static void mixer_setup(struct mod16 *m)
{
    static const u32 types[5] = { MIXERLINE_COMPONENTTYPE_DST_SPEAKERS, MIXERLINE_COMPONENTTYPE_SRC_WAVEOUT,
                                  MIXERLINE_COMPONENTTYPE_SRC_SYNTHESIZER, MIXERLINE_COMPONENTTYPE_SRC_COMPACTDISC,
                                  MIXERLINE_COMPONENTTYPE_SRC_LINE };
    segptr fn = w_proc(m->hmod, "mxdMessage");
    if (!fn || mx.m)
        return;
    if (!enable(fn, m, MXDM_GETNUMDEVS))
        return;
    memset(&b16.xo, 0, sizeof b16.xo);
    b16.xo.hmx = 1;
    b16.xo.devnode = m->devnode;
    b16.user = 0;
    if (entry(fn, 0, MXDM_OPEN, P16(user), P16(xo), 0))   /* CALLBACK_NULL */
        return;
    m->mxd = fn;
    mx.m = m;
    mx.user = b16.user;
    for (u32 i = 0; i < 5; i++) {
        mx.vol[i] = mx.mute[i] = -1;
        memset(&b16.l, 0, sizeof b16.l);
        b16.l.size = sizeof b16.l;
        b16.l.type = types[i];
        if (entry(fn, 0, MXDM_GETLINEINFO, mx.user, P16(l), MIXER_GETLINEINFOF_COMPONENTTYPE))
            continue;
        u32 line = b16.l.id;
        mx.chans[i] = b16.l.chans == 2 ? 2 : 1;
        mx.vol[i] = mx_control(line, MIXERCONTROL_CONTROLTYPE_VOLUME, i);
        mx.mute[i] = mx_control(line, MIXERCONTROL_CONTROLTYPE_MUTE, i);
        if (mx.vol[i] >= 0)
            hw_vol |= (u8)(1u << i);
        if (mx.mute[i] >= 0)
            hw_mute |= (u8)(1u << i);
        dbgout("winmm: native mixer line %u: \"%s\" volume %d (%d-%d) mute %d\n", i, b16.l.name, mx.vol[i],
               mx.min[i], mx.max[i], mx.mute[i]);
    }
    mx.fresh = 1;                       /* everything is sent the first time */
}

static void mx_details(int id, u32 chans, u32 l, u32 r)
{
    memset(&b16.cd, 0, sizeof b16.cd);
    b16.cd.size = sizeof b16.cd;
    b16.cd.id = (u32)id;
    b16.cd.chans = chans;
    b16.cd.cb = 4;
    b16.cd.details = P16(v);
    b16.v[0] = l;
    b16.v[1] = r;
    entry(mx.m->mxd, 0, MXDM_SETCONTROLDETAILS, mx.user, P16(cd), MIXER_SETCONTROLDETAILSF_VALUE);
}

/* card.vol and card.mute to the driver's controls */
static void drv16_mixer(void)
{
    if (!mx.m)
        return;
    const u32 *v = card.vol;
    for (u32 i = 0; i < 5; i++) {
        if (mx.vol[i] >= 0 && (v[i] != mx.set[i] || mx.fresh)) {
            u32 span = (u32)(mx.max[i] - mx.min[i]);
            u32 l = (u32)mx.min[i] + (u32)((u64)(v[i] & 0xFFFF) * span / 0xFFFF);
            u32 r = (u32)mx.min[i] + (u32)((u64)(v[i] >> 16) * span / 0xFFFF);
            mx_details(mx.vol[i], mx.chans[i], l, r);
            mx.set[i] = v[i];
        }
        if (mx.mute[i] >= 0 && (((card.mute ^ mx.muted) >> i & 1) || mx.fresh))
            mx_details(mx.mute[i], 1, card.mute >> i & 1, 0);
    }
    mx.muted = card.mute;
    mx.fresh = 0;
}

/* ------------------------------------------------------------ MIDI in */

/* midMessage: the MIDI input devices of the same drivers (midiin.c). The
 * driver reports input through DriverCallback; WINMM opens it with
 * CALLBACK_FUNCTION and W16HOST's W98RW_MIDIINCB entry as the callback,
 * which hands (hDevice, msg, dwUser, p1, p2) to midiin_from_driver as
 * they are, at whatever time the driver calls. Buffers for system
 * exclusives are 16-bit headers of ours (ih) over the program's own data,
 * mapped with a selector while the driver has them. */
#define NIH 32
static struct {
    struct mhdr16 h[NIH];
} ib;
static segptr ibp, in_cb;
static u8 ih_used[NIH];
static segptr ih_data[NIH];
#define IP16(f) (ibp + (u32)((u8 *)&ib.f - (u8 *)&ib))

/* the callback for input is there */
static int midin_ready(void)
{
    if (ibp)
        return in_cb != 0;
    ibp = w_map(&ib, sizeof ib);
    u16 mm = w_load("MMSYSTEM");
    void (WINAPI *hook)(void *) = (void *)GetProcAddress(GetModuleHandleA("W16HOST.DLL"), "W16_SetMidiInHook");
    in_cb = mm && hook ? w_proc(mm, "W98RW_MIDIINCB") : 0;
    if (hook)
        hook(midiin_from_driver);
    if (!in_cb)
        dbgout("winmm: no MIDI input callback in W16HOST\n");
    return in_cb != 0;
}

static int midi_hosted(void);

int n16_midiin_count(void)
{
    return midi_hosted() ? nidv : 0;
}

void n16_midiin_caps(int i, MIDIINCAPSA *c)
{
    struct icaps16 *s = &idv[i].c.i;
    c->wMid = s->mid;
    c->wPid = s->pid;
    c->vDriverVersion = s->ver;
    strncpy_(c->szPname, s->name, sizeof c->szPname);
    c->dwSupport = s->support;
}

int n16_midiin_open(int i, u16 hdev) { return midi_open(&idv[i], hdev, in_cb); }

static void ih_free(int k)
{
    if (ih_data[k])
        w_unmap(ih_data[k]);
    ih_data[k] = 0;
    ih_used[k] = 0;
}

int n16_midiin_close(int i)
{
    struct mdev *v = &idv[i];
    u32 r = (u16)mmsg(v, M_CLOSE + MIDM_OFS, 0, 0);
    if (!r)
        v->open = 0;
    return (int)r;
}

int n16_midiin_start(int i) { return (int)(u16)mmsg(&idv[i], MIDM_START, 0, 0); }
int n16_midiin_stop(int i) { return (int)(u16)mmsg(&idv[i], MIDM_STOP, 0, 0); }
int n16_midiin_reset(int i) { return (int)(u16)mmsg(&idv[i], MIDM_RESET, 0, 0); }

/* a program's buffer to the driver: the 16:16 header that stands for it
 * (0 and the error if the driver refuses it) */
u32 n16_midiin_add(int i, void *data, u32 len, int *err)
{
    int k = 0;
    while (k < NIH && ih_used[k])
        k++;
    if (k == NIH || !len || len > 0xFFFF) {
        *err = k == NIH ? MMSYSERR_NOMEM : MMSYSERR_INVALPARAM;
        return 0;
    }
    ih_used[k] = 1;
    ih_data[k] = w_map(data, len);
    struct mhdr16 *h = &ib.h[k];
    memset(h, 0, sizeof *h);
    h->data = ih_data[k];
    h->len = len;
    segptr hp = IP16(h[0]) + (u32)k * sizeof *h;
    u32 r = (u16)mmsg(&idv[i], M_PREPARE + MIDM_OFS, hp, sizeof *h);
    if (r == MMSYSERR_NOTSUPPORTED || r == 0)       /* MMSYSTEM prepares it itself */
        h->flags |= MHDR_PREPARED;
    h->flags &= ~(MHDR_DONE | MHDR_INQUEUE);    /* the driver sets INQUEUE: a header that has it is refused */
    r = (u16)mmsg(&idv[i], MIDM_ADDBUFFER, hp, sizeof *h);
    if (r) {
        ih_free(k);
        *err = (int)r;
        return 0;
    }
    *err = 0;
    return hp;
}

/* a header the driver gave back (MIM_LONGDATA): bytes recorded; it is
 * unprepared and freed; -1 if it is not one of ours */
int n16_midiin_done(int i, u32 hp)
{
    if (!ibp || hp < IP16(h[0]) || (hp - IP16(h[0])) % sizeof ib.h[0] || (hp - IP16(h[0])) / sizeof ib.h[0] >= NIH)
        return -1;
    int k = (int)((hp - IP16(h[0])) / sizeof ib.h[0]);
    if (!ih_used[k])
        return -1;
    u32 rec = ib.h[k].recorded;
    if (i >= 0 && i < nidv)
        mmsg(&idv[i], M_UNPREPARE + MIDM_OFS, hp, sizeof ib.h[k]);
    ih_free(k);
    return (int)rec;
}

u32 n16_midiin_message(int i, u32 m, u32 a, u32 b) { return midi_message(&idv[i], m, a, b); }

static void more_setup(void)
{
    if (n.m.hmod) {
        mods[0] = n.m;
        nmods = 1;
    }
    char more[80];
    if (n.m.hmod && env_get("W98RW_DRV16MORE", more, sizeof more))
        more_load(more, n.key, n.m.devnode);
    if (n.key[0]) {
        more_from_key(n.key, n.m.devnode, "midi");
        more_from_key(n.key, n.m.devnode, "mixer");
    }
    /* the wave driver's own devices are to come before the other drivers'
     * of its card, and the other cards' before these (SB16SND, then SBFM) */
    u32 own = nmods;
    other_cards();
    for (u32 i = 0; i < nmods; i++) {
        struct mod16 *m = &mods[i < own ? own - 1 - i : i];
        midi_setup(m, m->mod = w_proc(m->hmod, "modMessage"), 0);
    }
    for (u32 i = 0; i < nmods; i++) {
        struct mod16 *m = &mods[i < own ? own - 1 - i : i];
        m->mid = w_proc(m->hmod, "midMessage");
        if (m->mid && !midin_ready())
            m->mid = 0;
        midi_setup(m, m->mid, MIDM_OFS);
    }
    for (u32 i = 0; n.m.hmod && i < nmods && !mx.m; i++)
        if (mods[i].devnode == n.m.devnode)   /* the wave card's mixer */
            mixer_setup(&mods[i]);
    if (mx.m) {
        drv16_drv.mixer = drv16_mixer;
        drv16_mixer();
    }
}

/* The MIDI devices of the 16-bit drivers. Without a 16-bit wave driver
 * (another backend plays, or none) the cards with only a MIDI driver are
 * looked for here, unless W98RW_SOUND asks for another backend. */
static int midi_hosted(void)
{
    if (card_probe() && card.drv == &drv16_drv)
        return 1;
    if (card.probing || n.m.hmod)
        return 0;
    if (!midi_tried) {
        char want[16];
        midi_tried = 1;
        if (env_get("W98RW_SOUND", want, sizeof want) && stricmp_(want, "auto") && stricmp_(want, "native"))
            return 0;
        card.probing = 1;               /* the driver may call WINMM */
        if (reg_init())
            more_setup();
        card.probing = 0;
    }
    return nmods != 0;
}

/* for midi.c: the native MIDI output devices */
int n16_midi_count(void) { return midi_hosted() ? nmdv : 0; }

void n16_midi_caps(int i, MIDIOUTCAPSA *c)
{
    struct mcaps16 *s = &mdv[i].c.o;
    c->wMid = s->mid;
    c->wPid = s->pid;
    c->vDriverVersion = s->ver;
    strncpy_(c->szPname, s->name, sizeof c->szPname);
    c->wTechnology = s->tech;
    c->wVoices = s->voices;
    c->wNotes = s->notes;
    c->wChannelMask = s->chmask;
    c->dwSupport = s->support;
}

int n16_midi_open(int i) { return midi_open(&mdv[i], 0x10 + (u32)i, 0); }

/* no reset first: midiOutClose sends none in SE, and all notes off is
 * 4 KB of messages, more than a second at a MIDI port */
void n16_midi_close(int i)
{
    struct mdev *v = &mdv[i];
    if (!v->open)
        return;
    mmsg(v, M_CLOSE, 0, 0);
    v->open = 0;
}

void n16_midi_short(int i, u32 m)
{
    if (mdv[i].open)
        mmsg(&mdv[i], MODM_DATA, m, 0);
}

/* a long message, up to 64 KiB, waited for (the header is ours) */
int n16_midi_long(int i, const u8 *d, u32 len)
{
    struct mdev *v = &mdv[i];
    if (!v->open || !len || len > 0xFFFF)
        return MMSYSERR_INVALPARAM;
    segptr dp = w_map(d, len);
    memset(&b16.h, 0, sizeof b16.h);
    b16.h.data = dp;
    b16.h.len = len;
    u32 r = mmsg(v, M_PREPARE, P16(h), sizeof b16.h);
    if (r == MMSYSERR_NOTSUPPORTED || r == 0)
        b16.h.flags |= MHDR_PREPARED;
    r = (u16)mmsg(v, MODM_LONGDATA, P16(h), sizeof b16.h);
    for (u32 t0 = now_ms(); !r && !(b16.h.flags & MHDR_DONE) && now_ms() - t0 < 2000; )
        delay_ms(1);
    mmsg(v, M_UNPREPARE, P16(h), sizeof b16.h);
    w_unmap(dp);
    return (int)r;
}

void n16_midi_reset(int i)
{
    if (mdv[i].open)
        mmsg(&mdv[i], MODM_RESET, 0, 0);
}

/* the program ended with the device open: its notes too */
void n16_midi_drop(int i)
{
    n16_midi_reset(i);
    n16_midi_close(i);
}

int n16_midi_get_volume(int i, u32 *vol)
{
    b16.v[0] = 0;
    u32 r = (u16)mmsg(&mdv[i], MODM_GETVOLUME, P16(v), mdv[i].m->devnode);
    *vol = b16.v[0];
    return (int)r;
}

int n16_midi_set_volume(int i, u32 vol)
{
    return (int)(u16)mmsg(&mdv[i], MODM_SETVOLUME, vol, mdv[i].m->devnode);
}

u32 n16_midi_message(int i, u32 m, u32 a, u32 b) { return midi_message(&mdv[i], m, a, b); }

static void more_unload(void)
{
    for (u32 i = 0; i < nmdv; i++)
        n16_midi_drop((int)i);
    for (u32 i = 0; i < nidv; i++)
        if (idv[i].open)
            n16_midiin_close((int)i);
    if (mx.m) {
        entry(mx.m->mxd, 0, MXDM_CLOSE, mx.user, 0, 0);
        mx.m = NULL;
    }
    for (u32 i = 0; i < nmods; i++) {
        struct mod16 *m = &mods[i];
        segptr fn[3] = { m->mod, m->mid, m->mxd };
        for (int k = 0; k < 3; k++)
            if (fn[k])
                entry(fn[k], 0, DRVM_EXIT, 0, 0, m->devnode);
        if (m->hmod != n.m.hmod)        /* the wave driver is drv16_unload's */
            drv_close(m);
    }
    memset(mods, 0, sizeof mods);
    nmods = nmdv = nidv = midi_tried = 0;
}

struct drv drv16_drv = {
    .id = "native", .probe = drv16_probe, .supports = drv16_supports, .start = drv16_start, .stop = drv16_stop,
    .pos = drv16_pos, .pause = drv16_pause, .ahead = drv16_ahead, .reset = drv16_reset,
};

/* The DPMI client ends (W32RUN exits): the driver's code goes with it,
 * while its VxD stays. The devices close, and the driver is told it is
 * done, as on shutdown, so the VxD no longer calls it back. */
void drv16_unload(void)
{
    if (nmods)
        more_unload();
    if (!n.m.hmod)
        return;
    side_close(&out);
    side_close(&in);
    if (out.msg)
        entry(out.msg, 0, DRVM_EXIT, out.user, 0, n.m.devnode);
    if (in.msg)
        entry(in.msg, 0, DRVM_EXIT, in.user, 0, n.m.devnode);
    out.msg = in.msg = 0;
    drv_close(&n.m);
    n.m.hmod = 0;
    if (card.drv == &drv16_drv) {       /* the next process to use WINMM loads it again */
        card.probed = card.present = 0;
        card_next = 0;
        card.out_name[0] = card.in_name[0] = 0;
        card.drv = NULL;
    }
}
