/* WDM audio drivers (docs/WDM.md): the sound card is a kernel streaming
 * filter of a .SYS driver on PortCls, and WINMM plays and records through
 * one of its pins, the way a program does that opens the filter itself
 * (there is no KMixer or SysAudio). Written from the Windows DDK
 * documentation of kernel streaming: the KSPROPSETID_Pin properties that
 * describe a filter's pins, KSPIN_CONNECT, the connection states, and
 * IOCTL_KS_WRITE_STREAM / IOCTL_KS_READ_STREAM.
 *
 * The rest of WINMM sees a chip that plays card.ring over and over
 * (card.c). Here the ring is cut into pieces that go to the pin in
 * overlapped stream writes, a few at a time: KERNEL32 hands each piece's
 * data to the kernel when it is sent, so the ring may be written again
 * behind the pieces sent, and the "chip's position" is where the next
 * piece starts. Each position read collects the writes that finished
 * and sends the next pieces: NQ of them at the driver at most, and no
 * more than LEAD pieces ahead of what the hardware played (the pin's
 * KSPROPERTY_AUDIO_POSITION), which is the latency. ReactOS's PortCls as
 * we patch it (ntkern/reactos/patches) writes what it is given into its
 * cyclic buffer right ahead of the hardware. Closing waits until the
 * hardware played what was sent. Recording is the same with reads into
 * rec.ring: the position is the end of the last read that finished.
 *
 * A filter is used when the kernel has a device interface of the class
 * KSCATEGORY_RENDER (or _CAPTURE) with a streaming sink pin for PCM. It
 * comes before the chips' own drivers (card.c): the chip is the driver's.
 * The handles belong to the process that opened the card, as card.owner.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include <ks.h>
#include <ksmedia.h>

#define IOCTL_PROP 0x2F0003u            /* IOCTL_KS_PROPERTY: METHOD_NEITHER */
#define IOCTL_WRITE 0x2F8013u           /* IOCTL_KS_WRITE_STREAM */
#define IOCTL_READ 0x2F4017u            /* IOCTL_KS_READ_STREAM */

static const GUID cat_render = { 0x65E8773E, 0x8F56, 0x11D0, { 0xA3, 0xB9, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };
static const GUID cat_capture = { 0x65E8773D, 0x8F56, 0x11D0, { 0xA3, 0xB9, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };
static const GUID set_pin = { 0x8C134960, 0x51AD, 0x11CF, { 0x87, 0x8A, 0x94, 0xF8, 0x01, 0xC1, 0x00, 0x00 } };
static const GUID set_audio = { 0x45FFAAA0, 0x6E1B, 0x11D0, { 0xBC, 0xF2, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID set_conn = { 0x1D58C920, 0xAC9B, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID if_standard = { 0x1A8766A0, 0x62CE, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID med_standard = { 0x4747B320, 0x62CE, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID fmt_audio = { 0x73647561, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID fmt_pcm = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID fmt_wave = { 0x05589F81, 0xC356, 0x11CE, { 0xBF, 0x01, 0x00, 0xAA, 0x00, 0x55, 0x59, 0x5A } };
static const GUID fmt_wildcard = { 0x00000000, 0x0000, 0x0000, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } };
static const GUID fmt_any = { 0xAA2D7B00, 0x5D14, 0x11CF, { 0xAB, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } };

static const WCHAR pin_class[] = L"{146F1A80-4791-11D0-A5D6-28DB04C10000}";    /* KSSTRING_Pin */

static int same(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof *a); }

/* One direction: the filter (found by the probe, kept as its name, since
 * WINMM's data is shared by the processes and handles are not), its pin
 * and what the pin takes. */
#define MAX_RANGES 8
#define NQ 4                            /* pieces at the driver at once */
#define PIECE_MS 20                     /* a piece: 20 ms of sound, at most an eighth of the ring */
#define LEAD 3                          /* pieces written ahead of the hardware */

struct side {
    char path[160];
    u32 pin_id;
    u32 nranges;
    struct { u32 ch, bmin, bmax, rmin, rmax; } r[MAX_RANGES];
    HANDLE filter, pin;
    u8 *ring;
    u32 size, piece;                    /* the ring and one piece, in bytes */
    u32 next;                           /* ring offset of the next piece to send */
    u32 done;                           /* reading: ring offset up to which the reads finished */
    u32 head, tail;                     /* pieces sent and finished */
    u32 sent;                           /* bytes sent since the open */
    u32 off[NQ];                        /* where each piece in flight starts */
    KSSTREAM_HEADER hdr[NQ];
    OVERLAPPED ov[NQ];
};
static struct side out, in;
extern struct drv wdm_drv;

static HANDLE (WINAPI *create_rel)(HANDLE, const void *, DWORD);
static DWORD (WINAPI *iface)(const GUID *, DWORD, LPSTR, DWORD);

static int prop(HANDLE h, const GUID *set, u32 id, u32 flags, const void *extra, u32 nextra, void *buf,
                u32 n, DWORD *got)
{
    struct { KSPROPERTY p; u8 more[8]; } q;
    memset(&q, 0, sizeof q);
    q.p.Set = *set;
    q.p.Id = id;
    q.p.Flags = flags;
    if (nextra)
        memcpy(q.more, extra, nextra);
    DWORD dummy;
    return DeviceIoControl(h, IOCTL_PROP, &q, sizeof q.p + nextra, buf, n, got ? got : &dummy, NULL);
}

static int pin_prop(HANDLE f, u32 pin, u32 id, void *buf, u32 n, DWORD *got)
{
    u32 pp[2] = { pin, 0 };             /* KSP_PIN: PinId, Reserved */
    return prop(f, &set_pin, id, KSPROPERTY_TYPE_GET, pp, sizeof pp, buf, n, got);
}

/* The first pin of the filter that streams PCM into it (render) or out
 * of it (capture) and that a program connects to (a sink); its ranges. */
static int find_pin(HANDLE f, u32 flow, struct side *s)
{
    ULONG pins = 0;
    if (!prop(f, &set_pin, KSPROPERTY_PIN_CTYPES, KSPROPERTY_TYPE_GET, NULL, 0, &pins, sizeof pins, NULL))
        return 0;
    static u8 buf[2048];
    for (u32 p = 0; p < pins && p < 32; p++) {
        ULONG df = 0, com = 0;
        if (!pin_prop(f, p, KSPROPERTY_PIN_DATAFLOW, &df, sizeof df, NULL) || df != flow)
            continue;
        if (!pin_prop(f, p, KSPROPERTY_PIN_COMMUNICATION, &com, sizeof com, NULL) ||
            (com != KSPIN_COMMUNICATION_SINK && com != KSPIN_COMMUNICATION_BOTH))
            continue;
        DWORD got = 0;
        if (!pin_prop(f, p, KSPROPERTY_PIN_DATARANGES, buf, sizeof buf, &got) || got < sizeof(KSMULTIPLE_ITEM))
            continue;
        const KSMULTIPLE_ITEM *mi = (const KSMULTIPLE_ITEM *)buf;
        const u8 *at = buf + sizeof *mi, *end = buf + (got < mi->Size ? got : mi->Size);
        s->nranges = 0;
        for (u32 i = 0; i < mi->Count && at + sizeof(KSDATARANGE) <= end; i++) {
            const KSDATARANGE_AUDIO *r = (const KSDATARANGE_AUDIO *)at;
            u32 sz = r->DataRange.FormatSize;
            if (sz < sizeof(KSDATARANGE) || at + sz > end)
                break;
            if (sz >= sizeof *r && same(&r->DataRange.MajorFormat, &fmt_audio) &&
                (same(&r->DataRange.SubFormat, &fmt_pcm) || same(&r->DataRange.SubFormat, &fmt_wildcard)) &&
                (same(&r->DataRange.Specifier, &fmt_wave) || same(&r->DataRange.Specifier, &fmt_any)) &&
                s->nranges < MAX_RANGES) {
                s->r[s->nranges].ch = r->MaximumChannels;
                s->r[s->nranges].bmin = r->MinimumBitsPerSample;
                s->r[s->nranges].bmax = r->MaximumBitsPerSample;
                s->r[s->nranges].rmin = r->MinimumSampleFrequency;
                s->r[s->nranges].rmax = r->MaximumSampleFrequency;
                s->nranges++;
            }
            at += (sz + 7) & ~7u;
        }
        if (s->nranges) {
            s->pin_id = p;
            return 1;
        }
    }
    return 0;
}

/* the filters of a class, until one has a pin for us */
static int find_filter(const GUID *cls, u32 flow, struct side *s)
{
    for (u32 i = 0; i < 8; i++) {
        if (!iface(cls, i, s->path, sizeof s->path))
            break;
        HANDLE f = CreateFileA(s->path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED, NULL);
        if (f == INVALID_HANDLE_VALUE)
            continue;
        int ok = find_pin(f, flow, s);
        CloseHandle(f);
        if (ok)
            return 1;
    }
    s->path[0] = 0;
    return 0;
}

static int wdm_probe(void)
{
    create_rel = (void *)kernel32("W98RW_DeviceCreateRelative");
    iface = (void *)kernel32("W98RW_DeviceInterface");
    if (!create_rel || !iface || !find_filter(&cat_render, KSPIN_DATAFLOW_IN, &out))
        return 0;
    if (!find_filter(&cat_capture, KSPIN_DATAFLOW_OUT, &in))
        wdm_drv.rec_start = NULL;       /* no recording (wavein.c asks for rec_start) */
    strncpy_(card.name, "WDM Audio", sizeof card.name);
    card.mid = MM_MICROSOFT;
    card.pid_wave = MM_MSFT_GENERIC_WAVEOUT;
    card.pid_mixer = MM_MSFT_WSS_OEM_MIXER;
    card.max_ch = 2;
    for (u32 i = 0; i < out.nranges; i++)
        if (out.r[i].ch < card.max_ch)
            card.max_ch = (u8)(out.r[i].ch ? out.r[i].ch : 1);
    /* the mixer's master and wave volumes and mutes scale the samples as
     * they are sent (the driver's topology filter is not used) */
    card.mix_steps = 32;
    card.vol_master = card.vol_wave = card.vol_midi = card.vol_cd = card.vol_line = 0xFFFFFFFFu;
    card.mute = 0;
    dbgout("winmm: WDM filter %s, pin %u\n", out.path, out.pin_id);
    if (in.path[0])
        dbgout("winmm: WDM capture filter %s, pin %u\n", in.path, in.pin_id);
    return 1;
}

/* 16-bit PCM only (what every WDM audio driver takes), with as many
 * channels as the range has, up to two: WINMM converts the rest */
static int side_supports(const struct side *s, const struct pcm *f)
{
    if (f->bits != 16)
        return 0;
    for (u32 i = 0; i < s->nranges; i++) {
        u32 ch = s->r[i].ch > 2 ? 2 : s->r[i].ch;
        if (f->ch == ch && s->r[i].bmin <= 16 && s->r[i].bmax >= 16 && f->rate >= s->r[i].rmin &&
            f->rate <= s->r[i].rmax)
            return 1;
    }
    return 0;
}

static int wdm_supports(const struct pcm *f) { return side_supports(&out, f); }
static int wdm_rec_supports(const struct pcm *f) { return side_supports(&in, f); }

static int set_state(HANDLE pin, KSSTATE st)
{
    return prop(pin, &set_conn, KSPROPERTY_CONNECTION_STATE, KSPROPERTY_TYPE_SET, NULL, 0, &st, sizeof st, NULL);
}

static void side_close(struct side *s)
{
    if (s->pin) {
        set_state(s->pin, KSSTATE_PAUSE);
        set_state(s->pin, KSSTATE_STOP);
        CancelIo(s->pin);
        CloseHandle(s->pin);
    }
    if (s->filter)
        CloseHandle(s->filter);
    s->pin = s->filter = NULL;
}

static int side_open(struct side *s, const struct pcm *f, u8 *ring, u32 size)
{
    s->filter = CreateFileA(s->path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED, NULL);
    if (s->filter == INVALID_HANDLE_VALUE) {
        s->filter = NULL;
        return MMSYSERR_NODRIVER;
    }
    /* the pin's name: its class, a backslash, then KSPIN_CONNECT and
     * KSDATAFORMAT_WAVEFORMATEX */
    static struct {
        WCHAR cls[38], sep;
        KSPIN_CONNECT c;
        KSDATAFORMAT_WAVEFORMATEX w;
    } __attribute__((packed)) q;
    memset(&q, 0, sizeof q);
    memcpy(q.cls, pin_class, sizeof q.cls);
    q.sep = L'\\';
    q.c.Interface.Set = if_standard;
    q.c.Interface.Id = KSINTERFACE_STANDARD_STREAMING;
    q.c.Medium.Set = med_standard;
    q.c.Medium.Id = KSMEDIUM_TYPE_ANYINSTANCE;
    q.c.PinId = s->pin_id;
    q.c.Priority.PriorityClass = KSPRIORITY_NORMAL;
    q.c.Priority.PrioritySubClass = 1;
    u32 frame = pcm_frame(f);
    q.w.DataFormat.FormatSize = sizeof q.w;
    q.w.DataFormat.SampleSize = frame;
    q.w.DataFormat.MajorFormat = fmt_audio;
    q.w.DataFormat.SubFormat = fmt_pcm;
    q.w.DataFormat.Specifier = fmt_wave;
    q.w.WaveFormatEx.wFormatTag = WAVE_FORMAT_PCM;
    q.w.WaveFormatEx.nChannels = (WORD)f->ch;
    q.w.WaveFormatEx.nSamplesPerSec = f->rate;
    q.w.WaveFormatEx.nAvgBytesPerSec = f->rate * frame;
    q.w.WaveFormatEx.nBlockAlign = (WORD)frame;
    q.w.WaveFormatEx.wBitsPerSample = (WORD)f->bits;
    s->pin = create_rel(s->filter, &q, sizeof q);
    if (s->pin == INVALID_HANDLE_VALUE) {
        dbgout("winmm: the WDM pin did not open (%u Hz, %u channels): error %u\n", f->rate, f->ch,
               (unsigned)GetLastError());
        s->pin = NULL;
        side_close(s);
        return WAVERR_BADFORMAT;
    }
    if (!set_state(s->pin, KSSTATE_ACQUIRE) || !set_state(s->pin, KSSTATE_PAUSE)) {
        side_close(s);
        return MMSYSERR_ERROR;
    }
    s->ring = ring;
    s->size = size;
    s->piece = f->rate * frame / (1000 / PIECE_MS) / frame * frame;
    if (s->piece > size / 8 / frame * frame)
        s->piece = size / 8 / frame * frame;
    s->next = s->done = 0;
    s->head = s->tail = s->sent = 0;
    return MMSYSERR_NOERROR;
}

/* master times wave, per side, 0-65536; 65536 when nothing changes */
static u32 gain(int right)
{
    if (card.mute & 3)
        return 0;
    u32 m = right ? card.vol_master >> 16 : card.vol_master & 0xFFFF;
    u32 w = right ? card.vol_wave >> 16 : card.vol_wave & 0xFFFF;
    return m == 0xFFFF && w == 0xFFFF ? 65536 : m * w / 0xFFFF;
}

static short scratch[32768 / 8];       /* a piece with the volume applied (at most 1.5 eighths) */

static const void *scaled(const u8 *src, u32 n)
{
    u32 l = gain(0), r = card.hw.ch == 2 ? gain(1) : l;
    if ((l == 65536 && r == 65536) || n > sizeof scratch)
        return src;
    const short *s = (const short *)src;
    for (u32 i = 0; i < n / 2; i += card.hw.ch) {
        scratch[i] = (short)(s[i] * (int)l >> 16);
        if (card.hw.ch == 2)
            scratch[i + 1] = (short)(s[i + 1] * (int)r >> 16);
    }
    return scratch;
}

/* the next piece of the ring to the pin; KERNEL32 hands the data to the
 * kernel at once (docs/WDM.md), so a written piece may be a copy */
static int send_piece(struct side *s, DWORD code)
{
    u32 k = s->head % NQ, n = s->size - s->next < s->piece ? s->size - s->next : s->piece;
    if (s->size - s->next - n < s->piece / 2)
        n = s->size - s->next;          /* no small piece at the end of the ring */
    KSSTREAM_HEADER *h = &s->hdr[k];
    memset(h, 0, sizeof *h);
    h->Size = sizeof *h;
    h->FrameExtent = n;
    h->DataUsed = code == IOCTL_WRITE ? n : 0;
    h->Data = code == IOCTL_WRITE ? (void *)scaled(s->ring + s->next, n) : s->ring + s->next;
    memset(&s->ov[k], 0, sizeof s->ov[k]);
    DWORD got;
    if (!DeviceIoControl(s->pin, code, NULL, 0, h, sizeof *h, &got, &s->ov[k]) && GetLastError() != ERROR_IO_PENDING)
        return 0;
    s->off[k] = s->next;
    s->next = (s->next + n) % s->size;
    s->sent += n;
    s->head++;
    return 1;
}

/* how far the hardware played since the open (bytes), or -1 */
static int played(struct side *s, u32 *n)
{
    KSAUDIO_POSITION p;
    if (!prop(s->pin, &set_audio, KSPROPERTY_AUDIO_POSITION, KSPROPERTY_TYPE_GET, NULL, 0, &p, sizeof p, NULL))
        return 0;
    *n = (u32)p.PlayOffset;
    return 1;
}

/* collects the pieces that finished, in order, and sends more: a writer
 * keeps LEAD pieces ahead of what the hardware played (the driver takes
 * writes at once into its cyclic buffer), a reader NQ reads queued */
static void service(struct side *s, DWORD code, DWORD owner)
{
    if (!s->pin || owner != me())
        return;
    while (s->tail != s->head) {
        u32 k = s->tail % NQ;
        DWORD got;
        if (!GetOverlappedResult(s->pin, &s->ov[k], &got, FALSE) && GetLastError() == ERROR_IO_INCOMPLETE)
            break;
        s->done = (s->off[k] + s->hdr[k].FrameExtent) % s->size;
        s->tail++;
    }
    u32 hw = 0;
    int lead = code == IOCTL_WRITE && played(s, &hw);
    while (s->head - s->tail < NQ && (!lead || s->sent - hw < LEAD * s->piece) && send_piece(s, code))
        ;
}

static int wdm_start(const struct pcm *f)
{
    int r = side_open(&out, f, card.ring, card.ring_size);
    if (r)
        return r;
    service(&out, IOCTL_WRITE, card.owner);         /* the ring's silence first */
    if (!set_state(out.pin, KSSTATE_RUN)) {
        side_close(&out);
        return MMSYSERR_ERROR;
    }
    return MMSYSERR_NOERROR;
}

/* What WINMM wrote and sent is played to its end before the pin stops
 * (the driver holds what it was given ahead of the hardware): the
 * pin's KSPROPERTY_AUDIO_POSITION says how far the hardware played. */
static void wdm_stop(void)
{
    u32 end = (int)(card.written - out.sent) < 0 ? card.written : out.sent, t0 = now_ms();
    u32 hw;                             /* no Sleep: it would run the pump, which may close again */
    while (out.pin && !card.paused && now_ms() - t0 < 300 && played(&out, &hw) && (int)(hw - end) < 0)
        delay_ms(1);
    if (out.pin && !card.paused)
        delay_ms(2 * PIECE_MS);         /* what the controller fetched is still in its FIFO and the codec */
    side_close(&out);
}

static void wdm_pause(int on)
{
    if (out.pin)
        set_state(out.pin, on ? KSSTATE_PAUSE : KSSTATE_RUN);
}

/* the ring up to the next piece is the driver's */
static u32 wdm_pos(void)
{
    service(&out, IOCTL_WRITE, card.owner);
    return out.next;
}

static int wdm_rec_start(const struct pcm *f)
{
    int r = side_open(&in, f, rec.ring, rec.ring_size);
    if (r)
        return r;
    service(&in, IOCTL_READ, rec.owner);
    if (!set_state(in.pin, KSSTATE_RUN)) {
        side_close(&in);
        return MMSYSERR_ERROR;
    }
    return MMSYSERR_NOERROR;
}

static void wdm_rec_stop(void) { side_close(&in); }

/* the ring up to the end of the last read that finished holds data */
static u32 wdm_rec_pos(void)
{
    service(&in, IOCTL_READ, rec.owner);
    return in.done;
}

struct drv wdm_drv = {
    "wdm", wdm_probe, wdm_supports, wdm_start, wdm_stop, wdm_pause, wdm_pos, NULL, NULL,
    wdm_rec_supports, wdm_rec_start, wdm_rec_stop, wdm_rec_pos, NULL, 1,
};
