# win98rw top-level build. Run inside the toolchain container (see Dockerfile)
# or on any Linux with the packages from scripts/deps.sh.
NASM ?= nasm
B := build

all: images

$(B)/W98RW.COM: loader/w98rw.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

$(B)/freedos/boot.img:
	bash scripts/freedos.sh

images: $(B)/W98RW.COM $(B)/freedos/boot.img
	bash scripts/mkimages.sh

test: images
	bash scripts/test-qemu.sh

clean:
	rm -f $(B)/W98RW.COM $(B)/test.img $(B)/interactive.img
	rm -rf $(B)/logs

distclean:
	rm -rf $(B)

.PHONY: all images test clean distclean
