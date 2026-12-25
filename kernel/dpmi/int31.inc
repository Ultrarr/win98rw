/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

/* ------------------------------------------------------------ INT 31h */

/* The calls that reach DOS wait while another VM is inside it. 1: this one
 * does, and is made again (rewind bytes back). */
static int int31_waits(struct regs *r, u32 rewind)
{
    u32 fn = LO16(r->eax);
    return ((fn >= 0x0100 && fn <= 0x0102) || (fn == 0x0300 && (u8)r->ebx == 0x21)) && vm_dos_gate(r, rewind);
}

static void int31(struct regs *r)
{
    u32 fn = LO16(r->eax);
    u64 *d = sel_desc((u16)r->ebx);     /* what 0006h-000Ch are about */
    u32 v;
    set_cf(r, 0);
    own_by(r);
    if (int31_waits(r, 2))
        return;
    if (dpmi_trace > 0)
        kprintf("int31 %x bx=%x cx=%x dx=%x\n", fn, LO16(r->ebx), LO16(r->ecx), LO16(r->edx));
    if (fn >= 0x0006 && fn <= 0x000C && !d) {
        err(r, 0x8022);
        return;
    }
    switch (fn) {
    case 0x0000: {                  /* allocate LDT descriptors */
        int i = ldt_alloc(LO16(r->ecx) ? LO16(r->ecx) : 1);
        if (i < 0) err(r, 0x8011); else SET16(r->eax, LDT_SEL((u32)i));
        break;
    }
    case 0x0001:
        if (!free_client_sel(r, (u16)r->ebx)) { err(r, 0x8022); break; }
        /* a descriptor of 0002h is not meant to be freed; when one is,
         * 0002h must not hand the freed selector out again */
        for (u32 i = 0; i < H->nseg_cache; i++)
            if (LDT_IDX(H->seg_cache_sel[i]) == LDT_IDX(r->ebx & 0xFFFF)) {
                H->seg_cache_seg[i] = H->seg_cache_seg[H->nseg_cache - 1];
                H->seg_cache_sel[i] = H->seg_cache_sel[--H->nseg_cache];
                break;
            }
        break;
    case 0x0002: {                  /* real-mode segment to descriptor */
        u16 sel = seg_sel((u16)r->ebx);
        if (!sel) err(r, 0x8011); else SET16(r->eax, sel);
        break;
    }
    case 0x0003: SET16(r->eax, 8); break;
    case 0x0006:
        v = desc_base(*d);
        SET16(r->ecx, HI16(v));
        SET16(r->edx, v);
        break;
    case 0x0007:
        v = PAIR(r->ecx, r->edx);
        *d = (*d & 0x00FFFF000000FFFFull) | ((u64)(v & 0xFFFFFF) << 16) | ((u64)(v >> 24) << 56);
        break;
    case 0x0008:
        v = PAIR(r->ecx, r->edx);
        if (v > 0xFFFFF) {
            if ((v & 0xFFF) != 0xFFF) { err(r, 0x8021); break; }
            v >>= 12;
            *d |= 1ull << 55;
        } else {
            *d &= ~(1ull << 55);
        }
        *d = (*d & ~0x000F00000000FFFFull) | (v & 0xFFFF) | ((u64)((v >> 16) & 0xF) << 48);
        break;
    case 0x0009: {                  /* access rights: CL = access, CH = G/D/AVL */
        u64 n = (*d & ~(0xFFull << 40) & ~(0xDull << 52)) |
                ((u64)(r->ecx & 0xFF) << 40) | ((u64)((r->ecx >> 12) & 0xD) << 52);
        if (!desc_ok(n)) { err(r, 0x8021); break; }
        *d = n;
        break;
    }
    case 0x000A: {                  /* data alias of a code descriptor */
        int i = ldt_alloc(1);
        if (i < 0) { err(r, 0x8011); break; }
        H->ldt[i] = (*d & ~(0xFFull << 40)) | (0xF2ull << 40);
        SET16(r->eax, LDT_SEL((u32)i));
        break;
    }
    case 0x000B:
        v = sel_ptr((u16)r->es, rd(r, r->edi));
        poke32(v, (u32)*d);
        poke32(v + 4, (u32)(*d >> 32));
        break;
    case 0x000C: {
        v = sel_ptr((u16)r->es, rd(r, r->edi));
        u64 n = peek32(v) | ((u64)peek32(v + 4) << 32);
        if (!desc_ok(n)) { err(r, 0x8021); break; }
        *d = n;
        break;
    }
    case 0x000D: {                  /* allocate specific LDT descriptor BX (one of the first 16) */
        u32 i = LDT_IDX(r->ebx & 0xFFFF);
        if (!(r->ebx & 4) || !i || i >= LDT_SPECIFIC) { err(r, 0x8022); break; }
        if (H->ldt_used[i]) { err(r, 0x8011); break; }
        H->ldt_used[i] = H->own;
        H->ldt[i] = seg_desc(0, 0, 0xF2, 0x4);
        break;
    }
    case 0x0100:                    /* allocate DOS memory, BX paragraphs */
        dos_call(r, 0x48, done_dosalloc, LO16(r->ebx), 0);
        break;
    case 0x0101:
        if (!(d = sel_desc((u16)r->edx))) { err(r, 0x8022); break; }
        dos_call(r, 0x49, done_dosfree, LO16(r->edx), (u16)(desc_base(*d) >> 4));
        break;
    case 0x0102:
        if (!(d = sel_desc((u16)r->edx))) { err(r, 0x8022); break; }
        dos_call(r, 0x4A, done_dosresize, (LO16(r->edx) << 16) | LO16(r->ebx),
                 (u16)(desc_base(*d) >> 4));
        break;
    case 0x0200:                    /* get real-mode vector */
        SET16(r->ecx, peek16((r->ebx & 0xFF) * 4u + 2));
        SET16(r->edx, peek16((r->ebx & 0xFF) * 4u));
        break;
    case 0x0201: {
        u32 n = r->ebx & 0xFF;
        if (!H->rmvec_saved[n]) {
            H->rmvec_orig[n][0] = peek16(n * 4 + 2);
            H->rmvec_orig[n][1] = peek16(n * 4);
            H->rmvec_saved[n] = 1;
        }
        poke16(n * 4, (u16)r->edx);
        poke16(n * 4 + 2, (u16)r->ecx);
        break;
    }
    case 0x0202: {                  /* get exception handler BL */
        u32 n = r->ebx & 0xFF;
        if (n >= N_EXC) { err(r, 0x8021); break; }
        SET16(r->ecx, H->exc_hsel[n] ? H->exc_hsel[n] : SEL_HOSTCODE);
        v = H->exc_hsel[n] ? H->exc_hoff[n] : STUB_EXC + n * 4;
        r->edx = H->cl.bits32 ? v : (r->edx & 0xFFFF0000u) | LO16(v);
        break;
    }
    case 0x0203: {                  /* set exception handler BL to CX:(E)DX */
        u32 n = r->ebx & 0xFF, off = rd(r, r->edx);
        if (n >= N_EXC) { err(r, 0x8021); break; }
        int host = is_host32(LO16(r->ecx)) && off == STUB_EXC + n * 4;
        H->exc_hsel[n] = host ? 0 : LO16(r->ecx) | 3;
        H->exc_hoff[n] = host ? 0 : off;
        break;
    }
    case 0x0204:
        SET16(r->ecx, H->pmvec_sel[r->ebx & 0xFF]);
        r->edx = H->cl.bits32 ? H->pmvec_off[r->ebx & 0xFF] : (r->edx & 0xFFFF0000u) | LO16(H->pmvec_off[r->ebx & 0xFF]);
        break;
    case 0x0205:
        H->pmvec_sel[r->ebx & 0xFF] = LO16(r->ecx) | 3;
        H->pmvec_off[r->ebx & 0xFF] = rd(r, r->edx);
        break;
    case 0x0300: case 0x0301: case 0x0302:
        rm_call(r, fn);
        break;
    case 0x0303:                    /* real-mode callback (UPCALLS) */
        if (!UPCALLS) { err(r, 0x8001); break; }
        rmcb_alloc(r);
        break;
    case 0x0304:
        if (!UPCALLS) { err(r, 0x8001); break; }
        rmcb_free(r);
        break;
    case 0x0305:                    /* no state to save */
        SET16(r->eax, 0);
        SET16(r->ebx, ret_seg);
        SET16(r->ecx, (u16)(ret_off + 2));  /* the stub's RETF */
        /* a 16-bit client calls it with a 16-bit far call: the RETF in the
         * 16-bit view of the stubs page (Borland's RTM.EXE) */
        SET16(r->esi, H->cl.bits32 || !sel_host16 ? SEL_HOSTCODE : sel_host16);
        r->edi = STUB_RETF;
        break;
    case 0x0306:                    /* raw mode switch addresses */
        SET16(r->ebx, raw_seg);
        SET16(r->ecx, raw_off);
        SET16(r->esi, SEL_HOSTCODE);
        r->edi = STUB_RAW;
        break;
    case 0x0400:
        SET16(r->eax, 0x005A);
        SET16(r->ebx, 0x0001 | 0x0004); /* 32-bit, V86 mode */
        r->ecx = (r->ecx & ~0xFFu) | (boot.has_cpuid ? ((boot.cpu_sig >> 8) & 0xF) : 4);
        SET16(r->edx, ((u32)vpic_vector(0) << 8) | vpic_vector(8));
        break;
    case 0x0500: {                  /* free memory information */
        uptr p = sel_ptr((u16)r->es, rd(r, r->edi));
        /* what can be allocated counts the swap file's free room (the
         * desktop's pages make way, mem_alloc_at) */
        u32 avail = swap_used() || mm_overcommitted() ? mm_commit_frames() : mm_free_frames() + swap_free_pages();
        u32 freep = avail > 64 ? avail - 64 : 0;
        for (u32 i = 0; i < 48; i += 4)
            poke32(p + i, 0xFFFFFFFFu);
        poke32(p, freep * 4096);
        poke32(p + 4, freep);
        poke32(p + 8, freep);
        poke32(p + 0x0C, (CLIENT_LIN_END - CLIENT_LIN_BASE) / 4096);
        poke32(p + 0x10, mm_free_frames());
        poke32(p + 0x14, mm_phys_free_frames() + bc_borrowed() > 64 ? mm_phys_free_frames() + bc_borrowed() - 64 : 0);
        poke32(p + 0x18, mm_total_frames());
        poke32(p + 0x1C, (CLIENT_LIN_END - LIN_NEXT) / 4096);
        poke32(p + 0x20, swap_total_pages());   /* the paging file */
        poke32(p + 0x24, swap_free_pages());    /* ours: its free pages */
        poke32(p + 0x28, fmap_pages_read());    /* ours: pages read from programs' files */
        poke32(p + 0x2C, swap_dropped());       /* ours: of them, clean copies given up */
        break;
    }
    case 0x0501: {
        u32 lin, h = (u32)mem_alloc(PAIR(r->ebx, r->ecx), &lin);
        if (!h) { err(r, 0x8013); break; }
        SET16(r->ebx, HI16(lin)); SET16(r->ecx, lin);
        SET16(r->esi, 0); SET16(r->edi, h);
        break;
    }
    case 0x0504: {                  /* DPMI 1.0: allocate linear block, EBX = address or 0 */
        /* EDX bit 0: committed, as DPMI 1.0 has it */
        u32 lin, h = r->ebx == 1 ? 0 : (u32)mem_alloc_at(r->ecx, r->ebx, r->edx & 1, &lin);
        if (!h) { err(r, r->ebx ? 0x8012 : 0x8013); break; }
        r->ebx = lin;
        r->esi = h;
        break;
    }
    case 0x0502:
        v = PAIR(r->esi, r->edi);
        if (!handle_ok(v)) { err(r, 0x8023); break; }
        mem_free((int)v - 1);
        break;
    case 0x0503: {                  /* resize: new block, copy, free old */
        u32 h = PAIR(r->esi, r->edi), lin, size = PAIR(r->ebx, r->ecx);
        if (!handle_ok(h)) { err(r, 0x8023); break; }
        /* the old block's pages count as free for the new one */
        u32 old = H->blocks[h - 1].npages;
        H->dos_pages -= H->dos_quota ? old : 0;
        u32 nh = (u32)mem_alloc(size, &lin);
        H->dos_pages += H->dos_quota ? old : 0;
        if (!nh) { err(r, 0x8013); break; }
        u32 n = H->blocks[h - 1].size < size ? H->blocks[h - 1].size : size;
        memcpy((void *)lin, (void *)H->blocks[h - 1].lin, n);
        mem_free((int)h - 1);
        SET16(r->ebx, HI16(lin)); SET16(r->ecx, lin);
        SET16(r->esi, 0); SET16(r->edi, nh);
        break;
    }
    case 0x0600: {                  /* lock: the pages stay in memory for good */
        u32 lin = PAIR(r->ebx, r->ecx), n = PAIR(r->esi, r->edi);
        if (!DOSHOST && n && lin + n > lin)
            for (u32 a = lin & ~0xFFFu; a < lin + n && a >= (lin & ~0xFFFu); a += 4096)
                mm_lin2phys(a);     /* brought in from the swap file and pinned */
        break;
    }
    case 0x0601: case 0x0602: case 0x0603:
    case 0x0702: case 0x0703:
        break;                      /* a locked page stays pinned (our choice) */
    case 0x0604:
        SET16(r->ebx, 0);
        SET16(r->ecx, 4096);
        break;
    case 0x0800: {                  /* map physical memory */
        u32 phys = PAIR(r->ebx, r->ecx), size = PAIR(r->esi, r->edi);
        u32 off = phys & 0xFFF, npages = PAGES(off + size);
        /* The system client gets the VxDs' mapping, as on Windows 98: a
         * display driver maps the frame buffer here, its mini-VDD with
         * _MapPhysToLinear, and DirectDraw compares the addresses (Matrox).
         * It stays when the client ends. */
        if (!DOSHOST && (v = vmm_map_phys_user(phys, size))) {
            SET16(r->ebx, HI16(v)); SET16(r->ecx, v);
            break;
        }
        int b = block_new();
        /* a DOS VM's client maps into its own range: the shared arena is
         * the system client's. On Windows 98 it gets the VxDs' mapping too,
         * and Voodoo 3's GLIDE2X.OVL maps 16 MB of the board's 32 and uses
         * what is behind them: the new mapping goes on as far as theirs. */
        u32 lin = 0;
        if (b >= 0 && size && DOSHOST && phys + (size - 1) >= phys) {
            u32 more = PAGES(off + size + (vmm_mapped_to(phys, phys + (size - 1)) - (phys + (size - 1))));
            if (more > npages && (lin = lin_take(more)) != 0)
                npages = more;
        }
        if (!lin)
            lin = b < 0 || !size ? 0 : DOSHOST ? lin_take(npages) : shared_take(npages);
        if (!lin) { err(r, 0x8021); break; }
        if (!map_phys(lin, phys, npages, 0)) { err(r, 0x8013); break; }
        H->blocks[b] = (struct blk){ .lin = lin, .size = size, .npages = npages, .used = H->own, .phys_map = 1,
                                    .as = DOSHOST ? (u8)H->cur_as : AS_SHARED };
        v = lin + off;
        SET16(r->ebx, HI16(v)); SET16(r->ecx, v);
        break;
    }
    case 0x0801:
        break;
    case 0x0900: case 0x0901: case 0x0902: {
        u32 was = (u32)cur_if(r);
        if (DOSHOST) {
            if (fn != 0x0902)
                vif_set(fn == 0x0901);
        } else {
            if (fn == 0x0900) r->eflags &= ~EFL_IF;
            if (fn == 0x0901) r->eflags |= EFL_IF;
        }
        r->eax = (r->eax & ~0xFFu) | was;
        break;
    }
    case 0x0B00: {                  /* set debug watchpoint at BX:CX, DL bytes, DH type */
        u32 len = r->edx & 0xFF, type = (r->edx >> 8) & 0xFF, i;
        if ((len != 1 && len != 2 && len != 4) || type > 2) { err(r, 0x8021); break; }
        for (i = 0; i < 4 && H->wp_used[i]; i++)
            ;
        if (i == 4) { err(r, 0x8016); break; }
        /* DR7: R/W 00 execute, 01 write, 11 read or write; LEN 00, 01, 11 */
        H->wp_addr[i] = PAIR(r->ebx, r->ecx);
        H->wp_rwlen[i] = (u8)((type == 0 ? 0 : type == 1 ? 1 : 3) | (len == 1 ? 0 : len == 2 ? 1 : 3) << 2);
        if (type == 0)
            H->wp_rwlen[i] = 0;         /* execute: length 1 */
        H->wp_used[i] = 1;
        H->wp_hit &= (u8)~(1u << i);
        SET16(r->ebx, i);
        wp_load();
        break;
    }
    case 0x0B01: case 0x0B02: case 0x0B03: {    /* clear, state, reset watchpoint BX */
        u32 i = r->ebx & 0xFFFF;
        if (i >= 4 || !H->wp_used[i]) { err(r, 0x8023); break; }
        if (fn == 0x0B02) {
            SET16(r->eax, H->wp_hit >> i & 1);
        } else {
            H->wp_hit &= (u8)~(1u << i);
            if (fn == 0x0B01) {
                H->wp_used[i] = 0;
                wp_load();
            }
        }
        break;
    }
    case 0x0E00: {                  /* coprocessor status (DPMI 0.9) */
        /* bit 0: MP for the client, bit 2: a coprocessor is there, bits
         * 4-7 its type (3: 387, 4: 486 and later). A DOS extender asks
         * this before it lets the program use the FPU. */
        u32 fam = boot.has_cpuid ? (boot.cpu_sig >> 8) & 0xF : 4;
        u32 st = vm_fpu_present() ? 0x1 | 0x4 | ((fam >= 4 ? 4u : 3u) << 4) : 0;
        SET16(r->eax, st);
        break;
    }
    case 0x0E01:                    /* set coprocessor emulation: the FPU is used as it is */
        break;
    default:
        err(r, 0x8001);
        break;
    }
}
