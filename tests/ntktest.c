/* NTKTEST.VXD's checks (tests/ntktest.asm): NTKERN's VxD services from a
 * plain VxD, as the driver pack's display VxDs call them (docs/WDM.md,
 * "Services for VxDs"). At Device_Init NTOSKRNL is not running yet, so
 * the services answer as without a WDM layer; later, asked by WDMTEST,
 * they reach TESTWDM.SYS through NTOSKRNL. Results go to the log and to
 * WDMTEST.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdint.h>
#include "wdm/testwdm.h"

typedef uint32_t u32;
typedef uint16_t u16;

#define SC __attribute__((stdcall))
void dbg(const char *s);
u32 ntk_get_version(void);
u32 SC ntk_create_file(u32 *h, u32 acc, void *oa, void *iosb, void *size, u32 attrs, u32 share, u32 disp,
                       u32 opts, void *ea, u32 ealen);
u32 SC ntk_close(u32 h);
u32 SC ntk_read_file(u32 h, u32 ev, void *apc, void *ctx, void *iosb, void *buf, u32 len, void *off, void *key);
u32 SC ntk_write_file(u32 h, u32 ev, void *apc, void *ctx, void *iosb, const void *buf, u32 len, void *off,
                      void *key);
u32 SC ntk_ioctl(u32 h, u32 ev, void *apc, void *ctx, void *iosb, u32 code, void *in, u32 nin, void *out, u32 nout);
u32 SC ntk_internal_ioctl(u32 h, u32 ev, void *apc, void *ctx, void *iosb, u32 code, void *in, u32 nin, void *out,
                          u32 nout);
u32 SC ntk_queue_work_item(void *item, u32 type);
u32 ntk_pdo_to_devnode(u32 pdo);
u32 SC ntk_set_cache_type(u32 lo, u32 hi, u32 len, u32 type);
u32 SC ntk_cancel_io(u32 h, void *iosb);

#define STATUS_SUCCESS 0u
#define STATUS_INVALID_HANDLE 0xC0000008u
#define STATUS_INVALID_PARAMETER 0xC000000Du
#define STATUS_NOT_SUPPORTED 0xC00000BBu
#define STATUS_OBJECT_NAME_NOT_FOUND 0xC0000034u

struct ustr { u16 len, max; const u16 *buf; };
struct oattr { u32 len, root; const struct ustr *name; u32 attrs, sd, sqos; };
struct iosb { u32 status, info; };
struct work { u32 flink, blink; void (SC *fn)(void *); void *arg; };

static u32 boot_pass, boot_fail;
static volatile u32 work_ran;

static void SC work_fn(void *arg) { work_ran = (u32)arg; }

static void hex(char *d, u32 v)
{
    for (int i = 7; i >= 0; i--, v >>= 4)
        d[i] = "0123456789abcdef"[v & 15];
}

static void report(const char *what, u32 pass, u32 fail)
{
    char b[96];
    u32 n = 0;
    for (const char *p = "NTKTEST: "; *p; p++)
        b[n++] = *p;
    for (; *what; what++)
        b[n++] = *what;
    for (const char *p = ": passed "; *p; p++)
        b[n++] = *p;
    hex(b + n, pass);
    n += 8;
    for (const char *p = ", failed "; *p; p++)
        b[n++] = *p;
    hex(b + n, fail);
    n += 8;
    b[n++] = '\n';
    b[n] = 0;
    dbg(b);
}

#define CHECK(bits, bit, cond) do { if (cond) bits##_pass |= (bit); else bits##_fail |= (bit); } while (0)

static const u16 testwdm[] = { '\\', '?', '?', '\\', 'T', 'E', 'S', 'T', 'W', 'D', 'M', 0 };
static const struct ustr testwdm_name = { 22, 24, testwdm };

void ntktest_init(void)
{
    struct oattr oa = { sizeof oa, 0, &testwdm_name, 0x40, 0, 0 };    /* OBJ_CASE_INSENSITIVE */
    struct iosb io = { 0, 0 };
    u32 h = 0, v = 0, got;
    CHECK(boot, NB_VERSION, ntk_get_version() == 0x0410);
    CHECK(boot, NB_CREATE, ntk_create_file(&h, 0xC0000000u, &oa, &io, 0, 0, 0, 1, 0, 0, 0) ==
                           STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(boot, NB_HANDLE, ntk_close(0x1234) == STATUS_INVALID_HANDLE &&
                           ntk_read_file(0x1234, 0, 0, 0, &io, &v, 4, 0, 0) == STATUS_INVALID_HANDLE &&
                           ntk_ioctl(0x1234, 0, 0, 0, &io, IOCTL_TW_RESULTS, 0, 0, &v, 4) == STATUS_INVALID_HANDLE);
    CHECK(boot, NB_DEVNODE, ntk_pdo_to_devnode(0) == 0);
    struct work w = { 0, 0, work_fn, (void *)0x5A };
    work_ran = 0;
    got = ntk_queue_work_item(&w, 1);
    CHECK(boot, NB_WORK, got == STATUS_SUCCESS && work_ran == 0x5A);
    /* type 6 changes nothing; without MTRRs every request is refused */
    u32 none = ntk_set_cache_type(0xA0000, 0, 0x20000, 6);
    CHECK(boot, NB_CACHE, (none == STATUS_SUCCESS || none == STATUS_NOT_SUPPORTED) &&
                          ntk_set_cache_type(0, 1, 0x1000, 2) == STATUS_NOT_SUPPORTED &&
                          ntk_set_cache_type(0xA0000, 0, 0x20000, 9) ==
                              (none ? none : STATUS_INVALID_PARAMETER));
    report("at Device_Init, without NTOSKRNL", boot_pass, boot_fail);
}

static u32 full_pass, full_fail;

static void run_full(void)
{
    struct oattr oa = { sizeof oa, 0, &testwdm_name, 0x40, 0, 0 };
    struct iosb io = { 0, 0 };
    u32 h = 0;
    full_pass = full_fail = 0;
    u32 s = ntk_create_file(&h, 0xC0000000u, &oa, &io, 0, 0, 0, 1, 0, 0, 0);
    CHECK(full, NF_OPEN, s == STATUS_SUCCESS && h && io.status == STATUS_SUCCESS);
    if (s != STATUS_SUCCESS)
        return;
    u32 v = 5;
    io.status = io.info = ~0u;
    s = ntk_ioctl(h, 0, 0, 0, &io, IOCTL_TW_FACTORIAL, &v, 4, &v, 4);
    CHECK(full, NF_IOCTL, s == STATUS_SUCCESS && v == 120 && io.info == 4 && io.status == STATUS_SUCCESS);
    unsigned char back[8] = { 0 };
    u32 s1 = ntk_write_file(h, 0, 0, 0, &io, (const void *)"VxD", 3, 0, 0), n1 = io.info;
    u32 s2 = ntk_read_file(h, 0, 0, 0, &io, back, sizeof back, 0, 0), n2 = io.info;
    CHECK(full, NF_RW, s1 == STATUS_SUCCESS && n1 == 3 && s2 == STATUS_SUCCESS && n2 == 3 &&
                       back[0] == ('V' ^ 0xFF) && back[2] == ('D' ^ 0xFF));
    u32 pdo = 0;
    s = ntk_internal_ioctl(h, 0, 0, 0, &io, IOCTL_TW_INTERNAL_PDO, 0, 0, &pdo, 4);
    u32 node = s == STATUS_SUCCESS ? ntk_pdo_to_devnode(pdo) : 0;
    CHECK(full, NF_PDO, s == STATUS_SUCCESS && pdo && node && ntk_pdo_to_devnode((u32)&pdo) == 0);
    io.status = ~0u;
    CHECK(full, NF_CANCEL, ntk_cancel_io(h, &io) == STATUS_SUCCESS && io.status == STATUS_SUCCESS &&
                           ntk_cancel_io(0x1234, &io) == STATUS_INVALID_HANDLE);
    struct work w = { 0, 0, work_fn, (void *)0xA5 };
    work_ran = 0;
    s = ntk_queue_work_item(&w, 1);
    for (int i = 0; i < 20 && work_ran != 0xA5; i++)
        ntk_cancel_io(h, &io);          /* every call lets NTOSKRNL's threads run */
    CHECK(full, NF_WORK, s == STATUS_SUCCESS && work_ran == 0xA5);
    CHECK(full, NF_CLOSE, ntk_close(h) == STATUS_SUCCESS && ntk_close(h) == STATUS_INVALID_HANDLE);
}

/* DIOCParams: dwIoControlCode at 0Ch, lpvOutBuffer 18h, cbOutBuffer 1Ch,
 * lpcbBytesReturned 20h */
u32 ntktest_dioc(const u32 *p)
{
    u32 code = p[3], *out = (u32 *)p[6], nout = p[7], *got = (u32 *)p[8];
    if (code == 0)                      /* DIOC_OPEN */
        return 0;
    if (code == 0xFFFFFFFFu)            /* DIOC_CLOSEHANDLE */
        return 0;
    if ((code != 1 && code != 2) || !out || nout < 8)
        return 1;                       /* ERROR_INVALID_FUNCTION */
    if (code == 1) {
        out[0] = boot_pass;
        out[1] = boot_fail;
    } else {
        run_full();
        report("through NTOSKRNL and TESTWDM.SYS", full_pass, full_fail);
        out[0] = full_pass;
        out[1] = full_fail;
    }
    if (got)
        *got = 8;
    return 0;
}
