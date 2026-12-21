# SPDX-License-Identifier: GPL-2.0-or-later
# Separate from the EXITVXD clients despite sharing the SE boot filename.
.PHONY: vq-primary
vq-primary: $(B)/primary/VCTEST.EXE
$(B)/primary/VCTEST.EXE: $(v14_tools)/primary.c $(v14_tools)/primary.mk
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -Wextra -Werror -e _start@0 \
		-Wl,--no-insert-timestamp -o $@ $< -lkernel32 -lgcc
	@test "$$(wc -c < $@)" -le 8192
