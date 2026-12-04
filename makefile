# linegoroOS - Makefile (x86_64, GRUB / Multiboot2)
KERNEL := build/kernel.elf
ISO    := linegoroOS.iso

CC   := gcc
LD   := ld
NASM := nasm
MUSL_CC ?= musl-gcc
BASH_VERSION := 5.3
BASH_ARCHIVE := build/bash-$(BASH_VERSION).tar.gz
BASH_URL := https://ftp.gnu.org/gnu/bash/bash-$(BASH_VERSION).tar.gz

CFLAGS  := -std=gnu11 -O2 -g -Wall -Wextra -ffreestanding -fno-stack-protector \
           -fno-pic -fno-pie -m64 -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -Iinc
LDFLAGS := -static -z max-page-size=0x1000 -T linker.ld

rwildcard = $(foreach d,$(wildcard $(1)*/),$(call rwildcard,$d,$2)) $(wildcard $(1)$2)
C_SRCS := $(filter-out kernel/system/hello.c kernel/system/etc/panicNOW.c kernel/system/etc/ps.c,$(call rwildcard,kernel/,*.c))
KERNEL_ASM_SRCS := $(call rwildcard,kernel/,*.asm)
ASM_SRCS := $(wildcard boot/*.asm) \
            $(filter-out kernel/core/init/init.asm kernel/user/user_image.asm,$(KERNEL_ASM_SRCS))
OBJS := $(patsubst %.c,build/%.o,$(C_SRCS)) \
        $(patsubst %.asm,build/%.asm.o,$(ASM_SRCS)) \
        build/kernel/user/user_image.asm.o

.PHONY: all iso run clean help
all: $(KERNEL)

help:
	@printf 'linegoroOS targets:\n'
	@printf '  make          Build the kernel\n'
	@printf '  make iso      Build the bootable ISO\n'
	@printf '  make run      Build and run the ISO in QEMU\n'
	@printf '  make clean    Remove build artifacts and the ISO\n'

build/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/%.asm.o: %.asm
	@mkdir -p $(dir $@)
	$(NASM) -f elf64 $< -o $@

build/user/init.o: kernel/core/init/init.asm
	@mkdir -p $(dir $@)
	$(NASM) -f elf64 $< -o $@

build/user/init.elf: build/user/init.o kernel/user/linker.ld
	$(LD) -s -static -z max-page-size=0x1000 -T kernel/user/linker.ld $< -o $@

build/user/hello.elf: kernel/system/hello.c kernel/user/linker.ld
	@mkdir -p $(dir $@)
	$(MUSL_CC) -static -O2 -fno-pie -no-pie -Wl,-T,kernel/user/linker.ld $< -o $@

build/user/panicNOW.elf: kernel/system/etc/panicNOW.c kernel/user/linker.ld inc/syscall.h
	@mkdir -p $(dir $@)
	$(MUSL_CC) -static -O2 -fno-pie -no-pie -Iinc -Wl,-T,kernel/user/linker.ld $< -o $@

build/user/ps.elf: kernel/system/etc/ps.c kernel/user/linker.ld inc/syscall.h inc/task.h
	@mkdir -p $(dir $@)
	$(MUSL_CC) -static -O2 -fno-pie -no-pie -Iinc -Wl,-T,kernel/user/linker.ld $< -o $@

$(BASH_ARCHIVE):
	@mkdir -p $(dir $@)
	curl -fL --retry 3 $(BASH_URL) -o $@.tmp
	mv $@.tmp $@

build/user/bash.elf: tools/build-bash.sh kernel/user/linker.ld $(BASH_ARCHIVE)
	sh tools/build-bash.sh "$(CURDIR)" "$(abspath $(BASH_ARCHIVE))" "$(BASH_VERSION)"

build/kernel/user/user_image.asm.o: kernel/user/user_image.asm build/user/init.elf build/user/hello.elf build/user/panicNOW.elf build/user/ps.elf build/user/bash.elf
	@mkdir -p $(dir $@)
	$(NASM) -f elf64 $< -o $@

$(KERNEL): $(OBJS) linker.ld
	$(LD) $(LDFLAGS) $(OBJS) -o $@
	@grub-file --is-x86-multiboot2 $@ && echo "multiboot2 OK" || echo "WARNING: not a valid multiboot2 kernel"

iso: $(ISO)
$(ISO): $(KERNEL) boot/grub/grub.cfg README.md LICENSE THIRD_PARTY_NOTICES.md
	rm -rf iso_root && mkdir -p iso_root/boot/grub
	cp $(KERNEL) iso_root/boot/kernel.elf
	cp boot/grub/grub.cfg iso_root/boot/grub/grub.cfg
	cp README.md LICENSE THIRD_PARTY_NOTICES.md iso_root/
	grub-mkrescue -o $(ISO) iso_root

run: $(ISO)
	qemu-system-x86_64 -cdrom $(ISO) -m 256M \
		-debugcon file:qemu.log -global isa-debugcon.iobase=0xe9

clean:
	rm -rf build iso_root $(ISO)
	