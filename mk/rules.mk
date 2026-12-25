# Rule templates for guest programs, used as $(eval $(call NAME,...)): one
# line per program, driver or DOS file in the other files of mk/. The
# compiler and NASM write down the headers a source includes ($(B)/obj/dep),
# so name only generated files as prerequisites, and all headers of a program
# with several sources.
dep = $(B)/obj/dep/$1.d
guest_dirs = @mkdir -p $$(@D) $(dir $(call dep,$1))
guest_deps = -MMD -MP -MF $(call dep,$1) -MT $$@
GUESTLIBS := -lkernel32 -luser32 -lgdi32 -lgcc

# $(call pe,FILE,sources and other prerequisites,flags,libraries)
# A Win32 file without a C runtime, for tests and probes: i486 code on every
# CPU build (TESTARCH). The named libraries go before GUESTLIBS.
define pe
DEPFILES += $(call dep,$1)
$(B)/$1: $2
	$(guest_dirs)
	$(MINGW) $(TESTFLAGS) $(guest_deps) $(TESTLINK) $3 -o $$@ $(filter %.c %.o %.a,$2) $(addprefix -l,$4) $(GUESTLIBS)
endef

# $(call window,NAME,sources,flags,libraries), $(call console,...): NAME.EXE
# $(call dll,FILE,sources,flags,libraries)
window = $(call pe,$1.EXE,$2,-e _start@0 -Wl$(comma)--subsystem$(comma)windows:4.0 $3,$4)
console = $(call pe,$1.EXE,$2,-e _start@0 -Wl$(comma)--subsystem$(comma)console:4.0 $3,$4)
dll = $(call pe,$1,$2,-shared -e _DllMain@12 $3,$4)

# $(call crt,NAME,sources,flags,libraries): a console program on MSVCRT.DLL
define crt
DEPFILES += $(call dep,$1.EXE)
$(B)/$1.EXE: $2
	$(call guest_dirs,$1.EXE)
	$(MINGW) -O2 $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
		$(call guest_deps,$1.EXE) $(TESTLINK) -Wl,--subsystem,console:4.0 $3 -o $$@ $(filter %.c %.o,$2) $(addprefix -l,$4)
endef

# $(call resource,NAME,.rc file and what it includes): NAME.res.o
define resource
$(B)/$1.res.o: $2
	@mkdir -p $$(@D)
	$(WINDRES) -o $$@ $$<
endef

# $(call system_dll,FILE,base address,sources,libraries,objects and .def
# file,flags): one of our DLLs without a C runtime, from DllMain. Built for
# size, unless the flags say -O2. KERNEL32 and libgcc are always linked.
# Without what nothing uses, except in the DLLs that keep some of their
# functions together (PROCESS_END in w32/lib/mini.h).
dll_gc = $(if $(filter GDI32.DLL USER32.DLL WINMM.DLL,$1),,$(GC))

# $(call code_order,DLL,list): the functions of the list first in the code
# of $(B)/DLL (tools/codeorder.py): what the desktop runs is on fewer pages.
# The DLL's compiler and linker need $(call code_order_flags,DLL).
define code_order
$(B)/$1.ld: $2 tools/codeorder.py mk/toolchain.mk
	@mkdir -p $$(@D)
	$(MINGW) -shared -nostdlib -Wl,--verbose 2>/dev/null | python3 tools/codeorder.py script $2 > $$@
$(B)/$1: $(B)/$1.ld
endef
code_order_flags = -ffunction-sections -Wl,-T,$(B)/$1.ld
define system_dll
$(call pe_objects,$(basename $1),$3,$(GUIFLAGS) -Os $(dll_gc) $6)
$(B)/$1: $$($(basename $1)_OBJS) $5
	$(MINGW) $(GUIFLAGS) -Os $(dll_gc) $6 -Wl,--image-base,$2 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup \
		-o $$@ $$(filter %.o %.def,$$^) $(addprefix -l,$4) -lkernel32 -lgcc
endef

# $(call dosbin,FILE,assembly source,NASM flags): a flat 16-bit file, a DOS
# program or a hand-made NE driver
define dosbin
DEPFILES += $(call dep,$1)
$(B)/$1: $2
	$(guest_dirs)
	$(NASM) -f bin -w+all -I $(dir $2) -MD $(call dep,$1) -MT $$@ $3 -o $$@ $$<
endef

# $(call dosc,FILE,C source): a .COM file from GCC's 16-bit code
define dosc
$(B)/$1: $2 tools/cdswap/com.ld
	@mkdir -p $(B)/obj/dos
	$(CC) -m16 -march=i386 $(filter-out -O2,$(KERNEL_FLAGS)) -Os -fomit-frame-pointer -c -o $(B)/obj/dos/$1.o $$<
	$(LD) -m elf_i386 --no-warn-rwx-segments -T tools/cdswap/com.ld -o $(B)/obj/dos/$1.elf $(B)/obj/dos/$1.o
	$(OBJCOPY) -O binary $(B)/obj/dos/$1.elf $$@
endef

# $(call vxd,FILE,module,assembly source,C source,NASM flags,mkvxd.py flags)
# NASM and GCC objects linked at 0 with relocations, then made an LE file
# (tools/mkvxd.py). Without --dynamic it is a static VxD.
define vxd
DEPFILES += $(B)/obj/vxd/$1/asm.d $(if $4,$(B)/obj/vxd/$1/c.d)
$(B)/$1: $3 $4 tools/mkvxd.py tools/vxd.ld
	@mkdir -p $$(@D) $(B)/obj/vxd/$1
	$(NASM) -f elf32 -w+all -I $(dir $3) -MD $(B)/obj/vxd/$1/asm.d -MT $$@ $5 -o $(B)/obj/vxd/$1/asm.o $3
	$(if $4,$(CC) $(TESTVXD_FLAGS) -Os -Itests -MMD -MP -MF $(B)/obj/vxd/$1/c.d -MT $$@ -c -o $(B)/obj/vxd/$1/c.o $4)
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/obj/vxd/$1/elf \
		$(B)/obj/vxd/$1/asm.o $(if $4,$(B)/obj/vxd/$1/c.o $$(LIBGCC32))
	python3 tools/mkvxd.py $6 $(B)/obj/vxd/$1/elf $$@ $2
endef

# Open Watcom (scripts/ow.sh) for 16-bit C: Windows and DOS programs
OW := build/ow
OWENV := WATCOM=$(abspath $(OW)) PATH=$(abspath $(OW))/binl64:$$PATH INCLUDE=$(abspath $(OW))/h:$(abspath $(OW))/h/win
$(OW)/binl64/wcc: scripts/dos4gw.env scripts/ow.sh
	bash scripts/ow.sh
OWWIN := -bt=windows -ml -zW -zu -we
OWDOS := -bt=dos -3 -os -s -we -wx

# $(call ow,FILE,source and headers,wcc flags,link system,wlink directives)
define ow
$(B)/$1: $2 $(OW)/binl64/wcc
	@mkdir -p $(B)/obj/ow
	$$(OWENV) wcc -q $3 -fo=$(B)/obj/ow/$1.obj $$<
	$$(OWENV) wlink op q system $4 name $$@ file $(B)/obj/ow/$1.obj $5
endef
