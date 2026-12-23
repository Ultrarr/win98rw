/* SPDX-License-Identifier: GPL-2.0-or-later
 * Real-mode initialisation of static VxDs (docs/cleanroom/vxd-services.md,
 * section 22): the 16-bit object of a VxD that Windows' loader calls before
 * protected mode. Here it runs in VM 1 in virtual 8086 mode, from the
 * loader's 32 KiB buffer, before Sys_Critical_Init. It says whether the
 * VxD loads at all, and what the VxD gets as reference data. */
#include "vmmint.h"
#include "bootinfo.h"

#define OBJ_BIG 0x2000u             /* 32-bit object */
#define OBJ_DISCARD 0x10u
#define RET_OFF 0x4000u             /* the near return lands here, as on 98 (or past a larger object) */
#define STR_END 0x7000u             /* strings for the loader services end here, */
#define STACK_TOP 0x7FF0u           /* the stack is above */
#define ABORT_DEVICE_LOAD 1
#define ABORT_WIN386_LOAD 2
#define NO_FAIL_MESSAGE 0x8000u
#define MAX_LIST 64                 /* entries of the lists the code returns */

int vmm_in_real_init;
static u32 str_next;                /* the next string's offset in the buffer */
static struct { const char *v; u16 off; } strs[32];
static u32 nstrs;

static uptr buf(void) { return (uptr)boot.temp_seg << 4; }

/* A profile string where V86 code can read it; the same string comes back
 * at the same address, which is how "next" finds its place. 0: no room */
static u16 str_out(const char *v)
{
    for (u32 i = 0; i < nstrs; i++)
        if (strs[i].v == v)
            return strs[i].off;
    u32 n = strlen(v) + 1;
    if (nstrs == sizeof strs / sizeof strs[0] || str_next + n > STR_END) {
        kprintf("vmm: real-mode initialisation: no room for another profile string\n");
        return 0;
    }
    strs[nstrs].v = v;
    strs[nstrs].off = (u16)str_next;
    for (u32 i = 0; i < n; i++)
        poke8(buf() + str_next + i, (u8)v[i]);
    str_next += n;
    return strs[nstrs++].off;
}

static const char *str_in(u32 seg, u32 off, char *to, u32 cap)
{
    u32 i = 0;
    for (; i < cap - 1 && (to[i] = (char)peek8((seg << 4) + ((off + i) & 0xFFFF))) != 0; i++)
        ;
    to[i] = 0;
    return to;
}

static u32 number(const char *s, u32 base)
{
    u32 v = 0;
    for (;; s++) {
        u32 c = (u8)*s | 0x20, d = *s >= '0' && *s <= '9' ? (u32)(*s - '0') : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99;
        if (d >= base)
            return v;
        v = v * base + d;
    }
}

/* The loader services: a far call with the function in AX. */
static void ldr_service(struct regs *r)
{
    char sec[64], key[64];
    u32 fn = r->eax & 0xFFFF, cf = 0, zf = 0;
    const char *s = r->esi & 0xFFFF ? str_in(r->v86_ds & 0xFFFF, r->esi, sec, sizeof sec) : NULL, *v, *after = NULL;
    if (vmm_trace)
        kprintf("vmm: loader service %x from %x:%x, DS:SI %x:%x '%s', DI %x, CX %x, DX %x\n", fn, r->cs, r->eip,
                r->v86_ds & 0xFFFF, r->esi & 0xFFFF, s ? s : "", r->edi & 0xFFFF, r->ecx, r->edx);
    switch (fn) {
    case 1:                         /* the next line of the same key: ES:DX = the previous one's string */
        for (u32 i = 0; i < nstrs && !after; i++)
            if ((r->v86_es & 0xFFFF) == boot.temp_seg && strs[i].off == (r->edx & 0xFFFF))
                after = strs[i].v;
        if (!after) {
            cf = 1;
            break;
        }
        __attribute__((fallthrough));
    case 0: {                       /* profile string: ES:DX */
        u16 off;
        v = config_profile(s, str_in(r->v86_ds & 0xFFFF, r->edi, key, sizeof key), after);
        if (!v || !(off = str_out(v))) {
            cf = zf = 1;
            break;
        }
        r->v86_es = boot.temp_seg;
        r->edx = (r->edx & 0xFFFF0000u) | off;
        break;
    }
    case 2:                         /* reserved: 98 returns with nothing changed */
        break;
    case 3: case 4: case 5:         /* Boolean, decimal, hexadecimal: ECX */
        v = config_profile(s, str_in(r->v86_ds & 0xFFFF, r->edi, key, sizeof key), NULL);
        if (!v)
            cf = zf = 1;
        else if (fn != 3)
            r->ecx = number(v, fn == 4 ? 10 : 16);
        else if (config_boolean(v) >= 0)
            r->ecx = config_boolean(v) ? ~0u : 0;
        else
            cf = zf = 1;
        break;
    case 6: {                       /* copy DS:SI, CX bytes, to extended memory: EAX = its linear address */
        u32 n = r->ecx & 0xFFFF;
        u8 *p = heap_alloc((n + 3) & ~3u, 1);
        if (!p) {
            cf = 1;
            break;
        }
        for (u32 i = 0; i < n; i++)
            p[i] = peek8(((r->v86_ds & 0xFFFF) << 4) + ((r->esi + i) & 0xFFFF));
        r->eax = (u32)p;
        break;
    }
    default:                        /* 7 memory information, 100h on the registry: their registers are not known */
        kprintf("vmm: real-mode loader service %x is not known\n", fn);
        cf = 1;
    }
    r->eflags = (r->eflags & ~(u32)(EFL_CF | EFL_ZF)) | (cf ? EFL_CF : 0) | (zf ? EFL_ZF : 0);
    v86_retf(r);
}

/* The object the loader calls: 16-bit and not discardable. The header's
 * entry point says where in it, but not that it is there: VxDs of Windows
 * 3.x leave it 0. */
static int real_object(const struct le_image *img)
{
    for (u32 i = 0; i < img->nobj; i++)
        if (!(img->flags[i] & (OBJ_BIG | OBJ_DISCARD)) && img->size[i])
            return (int)i;
    return -1;
}

/* Runs img's real-mode initialisation, if it has one; 0 if the VxD must
 * not be loaded. */
int vmm_real_init(const struct le_image *img, struct ddb *d)
{
    static u16 svc_seg, svc_off;
    int o = real_object(img);
    if (o < 0)
        return 1;
    u32 n = img->size[o], ret = n > RET_OFF ? (n + 15) & ~15u : RET_OFF;
    if (!boot.temp_seg || ret + 0x100 > STR_END) {
        kprintf("vmm: %s: no room for its real-mode initialisation (%u bytes)\n", img->name, n);
        return 1;
    }
    if (!svc_seg && !v86_callback_try(ldr_service, &svc_seg, &svc_off)) {
        kprintf("vmm: %s: no V86 stub for its real-mode initialisation\n", img->name);
        return 1;
    }
    u16 seg = boot.temp_seg, nseg, noff;
    uptr at = buf();
    for (u32 i = 0; i < n; i++)
        poke8(at + i, ((const u8 *)img->base[o])[i]);
    /* a jump on to the stub that ends nested execution */
    vmm_nest_stub(&nseg, &noff);
    poke8(at + ret, 0xEA);
    poke16(at + ret + 1, noff);
    poke16(at + ret + 3, nseg);
    str_next = ret + 16;
    nstrs = 0;
    struct regs r;
    memset(&r, 0, sizeof r);
    r.eflags = EFL_VM | EFL_IOPL3 | EFL_IF | 2;
    r.cs = r.v86_ds = r.v86_es = r.ss = seg;
    r.esp = STACK_TOP - 2;
    poke16(at + r.esp, (u16)ret);
    r.eip = img->eip_obj == (u32)o + 1 && img->eip < n ? img->eip : 0;
    r.eax = 0x40A;                  /* the version Get_VMM_Version gives; BX: */
    r.ebx = d->req_device && vmm_dev_by_id(d->req_device) ? 1 : 0;  /* Duplicate_Device_ID */
    r.ecx = (u32)svc_seg << 16 | svc_off;
    r.esi = peek16(((uptr)boot.rm_cs << 4) + 0x2C);     /* the DOS environment */
    vmm_in_real_init = 1;
    vmm_run_v86(&r);
    vmm_in_real_init = 0;
    u32 ax = r.eax & 0xFFFF;
    kprintf("vmm: %s: real-mode initialisation: %x, reference data %x\n", img->name, ax, r.edx);
    if (ax) {
        if (!(ax & NO_FAIL_MESSAGE) || (ax & 0x7FFF) == ABORT_WIN386_LOAD)
            kprintf("vmm: %s cannot be loaded, its own initialisation refused\n", img->name);
        return 0;
    }
    d->ref_data = r.edx;
    if (r.ebx & 0xFFFF)             /* pages it wants nobody to use: we assign none by ourselves there */
        for (u32 i = 0, p; i < MAX_LIST && (p = peek16(at + ((r.ebx + i * 2) & 0xFFFF))) != 0; i++)
            kprintf("vmm: %s excludes V86 page %x\n", img->name, p);
    if (r.esi & 0xFFFF)             /* instance data: far pointer, size */
        for (u32 i = 0; i < MAX_LIST; i++) {
            uptr e = at + ((r.esi + i * 6) & 0xFFFF);
            u32 off = peek16(e), sg = peek16(e + 2), len = peek16(e + 4);
            if (!(off | sg))
                break;
            vm_add_instance((sg << 4) + off, len);
        }
    return 1;
}
