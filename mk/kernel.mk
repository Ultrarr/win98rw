KOBJS := $(addprefix $(B)/kernel/,entry.o isr.o main.o cpu.o pic.o mm.o v86.o vpic.o vtd.o vdmad.o vm.o vmouse.o vvga.o xms.o ems.o sndarb.o dpmi.o dpmi21.o dpmivideo.o dosrun.o p6emu.o heap.o le.o vmm.o vmmpage.o vmmev.o vmmfault.o vmmv86.o vmmsched.o vxdsys.o perf.o vmcpd.o vpowerd.o appy.o rminit.o dsound.o vpicd.o configmg.o cmnode.o cmrange.o isapnp.o ntk.o vxdldr.o dioc.o v86mmgr.o config.o regapi.o vxdcall.o console.o vdd.o dispdrv.o kdrv.o pcspk.o input.o ata.o fdc.o pccard.o bcache.o fat.o clock.o kfs.o kfsvol.o kfskept.o kfsdos.o kfslock.o kfsw32.o kfsrange.o mscdex.o usbgate.o usb.o uhci.o ohci.o usbhid.o usbmsd.o usbser.o com.o ios.o iosent.o ifsmgr.o fsdcall.o vcache.o vcdfsd.o fatfsd.o isofs.o lfn.o subst.o kio.o winexec.o dosstd.o vmclip.o lz4.o swap.o cold.o klog.o apm.o apmcall.o vcpi.o vcpisw.o fmap.o pci.o pcivxd.o gart.o lib.o) \
	$(B)/kernel/reg.o $(B)/kernel/stdvga.o $(B)/kernel/monitor.o $(B)/kernel/creg.o $(B)/kernel/ini.o $(B)/kernel/joy.o $(B)/kernel/isasound.o

$(eval $(call dosbin,W98RW.COM,loader/w98rw.asm,-DMIN_CPU=$(CPULEVEL)))
$(eval $(call dosbin,NEWVM.COM,tools/newvm/newvm.asm))
$(eval $(call dosbin,DOSMOUSE.COM,tools/dosmouse/dosmouse.asm))
$(eval $(call dosbin,START.COM,tools/start/start.asm))
$(eval $(call dosc,SUBST.COM,tools/subst/subst.c))

DEPFILES += $(KOBJS:.o=.d)

# The kernel stays in memory whole, so it is compiled for size (-Os), and
# for speed (-O2) only the files whose code runs all the time: file calls,
# memory, scheduling, interrupts and what a DOS program does to the machine.
# Rare parts of those files are marked COLD (types.h) and are small as well.
KERNEL_HOT := ata bcache clock cpu dpmi fat fmap heap kfs kfsdos kfsvol kfsw32 kio lib mm subst v86 vdd vm vmmsched vpic vpicd vtd vvga
$(KERNEL_HOT:%=$(B)/kernel/%.o): KERNEL_OPT := -O2

# The whole kernel is optimized at the link (-flto): a function no other
# file, no assembly and no table needs takes its arguments in registers, is
# inlined where it is called once, or is left out. What assembly calls and
# whose address is taken keeps C's calling convention. There is no
# frame pointer: the crash log prints the stack and does not follow EBP.
# The kernel reads and writes structures of DOS, VxDs and disks through
# pointers of other types, hence -fno-strict-aliasing.
# `make KERNEL_LTO=` builds it file by file, with every static function in
# kernel.elf's symbols.
KERNEL_OPT = -Os
KERNEL_LTO := -flto -fomit-frame-pointer -fno-strict-aliasing
# The USB stack is linked as it is, so that kernel.ld can keep it together
# (kernel/usbgate.c).
KERNEL_USB := usb uhci ohci usbhid usbmsd usbser
$(KERNEL_USB:%=$(B)/kernel/%.o): KERNEL_LTO := -fomit-frame-pointer -fno-strict-aliasing
KERNEL_CFLAGS = $(CFLAGS) $(KERNEL_OPT) $(KERNEL_LTO)
$(B)/kernel/%.o: kernel/%.c mk/kernel.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(CC) $(KERNEL_CFLAGS) $(DEPFLAGS) -c -o $@ $<

# A generated header must exist before the first dependency scan.
$(B)/kernel/ifsmgr.o: kernel/ifsmgr.c $(B)/cptab.h mk/kernel.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(CC) $(KERNEL_CFLAGS) $(DEPFLAGS) -I$(B) -c -o $@ $<

# Shared with the Win32 tools (registry, INI files).
$(B)/kernel/%.o: common/%.c mk/kernel.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(CC) $(KERNEL_CFLAGS) $(DEPFLAGS) -c -o $@ $<

$(B)/kernel/%.o: kernel/%.asm
	@mkdir -p $(B)/kernel
	$(NASM) -f elf32 -w+all -o $@ $<

$(B)/kernel.elf: $(KOBJS) kernel/kernel.ld tools/kerninit.py
	$(CC) $(KERNEL_CFLAGS) -flto-partition=one -fuse-linker-plugin -nostdlib -static -no-pie \
		-Wl,-z,noexecstack -Wl,--no-warn-rwx-segments -Wl,--build-id=none -Wl,--emit-relocs \
		-Wl,-T,kernel/kernel.ld -Wl,-Map,$(B)/kernel.map -o $@ $(KOBJS)
	python3 tools/kerninit.py $@ || { rm -f $@; exit 1; }

$(B)/W98RW.SYS: $(B)/kernel.elf
	$(OBJCOPY) -O binary $< $@
