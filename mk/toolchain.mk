# The i686-elf cross compiler from scripts/toolchain.sh when it is on PATH,
# otherwise the host's GCC with -m32.
TC := $(if $(shell command -v i686-elf-gcc 2>/dev/null),i686-elf-,)
NASM ?= nasm
ifeq ($(origin CC),default)
CC := $(TC)gcc
endif
ifeq ($(origin LD),default)
LD := $(TC)ld
endif
OBJCOPY ?= $(TC)objcopy
comma := ,

# Target CPU. Each build is compiled for one class of processor and its
# loader refuses to start on an older one (docs/BUILD.md):
#   CPU=486   (default) i486 instructions, tuned for the 486; runs on every
#             supported CPU. Output in build/.
#   CPU=pmmx  Pentium MMX (and AMD K6): Pentium scheduling, MMX guaranteed.
#             Output in build/pmmx/.
#   CPU=p2    Pentium II/III and Transmeta Crusoe: i686 with CMOV, FCMOV and
#             FCOMI, MMX; SSE only after a check at run time. Output in build/p2/.
# `make cpus` builds the images of all three.
# W32PROBE.EXE (the benchmark probe) and the test programs stay i486
# programs in every build, so that what measures and what checks the
# system is the same code on all three.
CPU ?= 486
ifeq ($(CPU),486)
ARCH := -march=i486 -mtune=i486
CPULEVEL := 4
else ifeq ($(CPU),pmmx)
ARCH := -march=pentium-mmx -mtune=pentium-mmx
CPULEVEL := 5
else ifeq ($(CPU),p2)
# Inline copies and fills (struct assignments, memset of a structure): GCC's
# Pentium Pro tuning uses a load/store loop at every size; the P6 and the
# Crusoe move strings fast from about 64 bytes on, so rep movsd/stosd there
P6STRING := -mmemcpy-strategy=unrolled_loop:64:noalign,rep_4byte:-1:noalign \
	-mmemset-strategy=unrolled_loop:64:noalign,rep_4byte:-1:noalign
ARCH := -march=pentium2 -mtune=pentium2 $(P6STRING)
CPULEVEL := 6
else
$(error CPU must be 486, pmmx or p2)
endif
B ?= $(if $(filter 486,$(CPU)),build,build/$(CPU))
# FreeDOS (scripts/freedos.sh) does not depend on the target CPU
FD := build/freedos

KERNEL_FLAGS := -O2 -std=gnu11 -Wall -Wextra -Werror \
	-ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin \
	-fno-asynchronous-unwind-tables -fno-omit-frame-pointer -mgeneral-regs-only \
	-fno-delete-null-pointer-checks
CFLAGS := -m32 $(ARCH) $(KERNEL_FLAGS)

# Every program and DLL is a Windows 4.0 file.
OSVER := -Wl,--major-os-version,4 -Wl,--minor-os-version,0

# Use the toolchain's i486 baseline for probes even with another compiler
# on PATH. A test driver must not inherit the system's CPU selection.
TESTARCH := -march=i486 -mtune=pentium
TESTFLAGS := -Os $(TESTARCH) -std=gnu11 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables \
	-Wall -Wextra -Werror -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unterminated-string-initialization -Wno-cast-function-type
TESTLINK := $(OSVER) -Wl,--disable-dynamicbase -Wl,--no-insert-timestamp
TESTVXD_FLAGS := -m32 $(TESTARCH) $(KERNEL_FLAGS)

MINGW ?= i686-w64-mingw32-gcc
# The icons (icons/, icons/README.md) are resources of the programs and
# DLLs that show them; windres finds them from the top directory.
ICONS := $(wildcard icons/*.ico icons/cursors/*.cur icons/toolbars/*.bmp icons/avi/*.avi)
WINDRES ?= $(patsubst %gcc,%windres,$(MINGW))

GUIFLAGS := -O2 $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
	-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib -shared \
	-fno-asynchronous-unwind-tables -Wl,--kill-at -Wl,--disable-dynamicbase \
	-Wl,--no-insert-timestamp $(OSVER) -s
# for a DLL: the functions and data nothing uses are left out
GC := -ffunction-sections -Wl,--gc-sections

# Emit dependencies alongside the object, including nested .inc files.
DEPFLAGS = -MMD -MP -MF $(basename $@).d -MT $@
DEPFILES :=

# $(call pe_objects,NAME,sources,flags) defines NAME_OBJS in link order.
# Keep the source path and the build variant: e.g. DINPUT8 uses the same
# files as DINPUT with another define, and several DLLs use their own mini.c.
define pe_objects
$1_OBJS := $(addprefix $(B)/obj/$1/,$(addsuffix .o,$(basename $2)))
DEPFILES += $$($1_OBJS:.o=.d)
$(B)/obj/$1/%.o: %.c $(lastword $(MAKEFILE_LIST)) mk/toolchain.mk
	@mkdir -p $$(@D)
	$$(MINGW) $(filter-out -Wl% -s,$3) $$(PE_EXTRA) $$(DEPFLAGS) -c -o $$@ $$<
endef
