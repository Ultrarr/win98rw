# SPDX-License-Identifier: GPL-2.0-or-later
# Separate from the EXITVXD clients despite sharing the SE boot filename.
.PHONY: vq-primary
vq-primary: $(B)/primary/VCTEST.EXE
$(eval $(call console,primary/VCTEST,$(v14_tools)/primary.c))
