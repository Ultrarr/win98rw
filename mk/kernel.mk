KOBJS := $(addprefix $(B)/kernel/,entry.o isr.o main.o cpu.o pic.o mm.o v86.o vpic.o vtd.o vdmad.o vm.o vmouse.o vvga.o xms.o ems.o sndarb.o dpmi.o dpmi21.o dpmivideo.o dosrun.o p6emu.o heap.o le.o vmm.o vmmpage.o vmmev.o vmmfault.o vmmv86.o vmmsched.o vxdsys.o perf.o vmcpd.o vpowerd.o appy.o rminit.o dsound.o vpicd.o configmg.o cmnode.o cmrange.o isapnp.o ntk.o vxdldr.o dioc.o v86mmgr.o config.o regapi.o vxdcall.o console.o vdd.o dispdrv.o kdrv.o pcspk.o input.o ata.o bcache.o fat.o clock.o kfs.o kfsvol.o kfsdos.o kfslock.o kfsw32.o mscdex.o usb.o uhci.o ohci.o usbhid.o usbmsd.o usbser.o com.o ios.o iosent.o ifsmgr.o vcache.o vcdfsd.o fatfsd.o isofs.o lfn.o subst.o kio.o winexec.o vmclip.o lz4.o swap.o cold.o klog.o apm.o apmcall.o vcpi.o vcpisw.o fmap.o pci.o pcivxd.o gart.o lib.o) \
	$(B)/kernel/reg.o $(B)/kernel/stdvga.o $(B)/kernel/creg.o $(B)/kernel/ini.o $(B)/kernel/joy.o $(B)/kernel/isasound.o

$(B)/W98RW.COM: loader/w98rw.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DMIN_CPU=$(CPULEVEL) -o $@ $<

$(B)/NEWVM.COM: tools/newvm/newvm.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

$(B)/DOSMOUSE.COM: tools/dosmouse/dosmouse.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

$(B)/START.COM: tools/start/start.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

$(B)/SUBST.COM: tools/subst/subst.c tools/cdswap/com.ld
	@mkdir -p $(B)
	$(CC) -m16 -march=i386 -Os $(filter-out -O2,$(KERNEL_FLAGS)) -fomit-frame-pointer -c -o $(B)/subst.o $<
	$(LD) -m elf_i386 --no-warn-rwx-segments -T tools/cdswap/com.ld -o $(B)/subst.elf $(B)/subst.o
	$(OBJCOPY) -O binary $(B)/subst.elf $@

DEPFILES += $(KOBJS:.o=.d)
$(B)/kernel/%.o: kernel/%.c mk/kernel.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

# A generated header must exist before the first dependency scan.
$(B)/kernel/ifsmgr.o: kernel/ifsmgr.c $(B)/cptab.h mk/kernel.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(DEPFLAGS) -I$(B) -c -o $@ $<

# Shared with the Win32 tools (registry, INI files).
$(B)/kernel/%.o: common/%.c mk/kernel.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

$(B)/kernel/%.o: kernel/%.asm
	@mkdir -p $(B)/kernel
	$(NASM) -f elf32 -w+all -o $@ $<

$(B)/kernel.elf: $(KOBJS) kernel/kernel.ld
	$(LD) -m elf_i386 -nostdlib -z noexecstack --no-warn-rwx-segments -T kernel/kernel.ld -Map $(B)/kernel.map -o $@ $(KOBJS)

$(B)/W98RW.SYS: $(B)/kernel.elf
	$(OBJCOPY) -O binary $< $@
