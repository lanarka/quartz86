# quartz86 - Quartz VM as a bootable bare-metal machine (no OS, no raylib)
#
#   make                 build build/quartz86.elf
#   make iso             bootable ISO with a demo program (see scripts/make-iso.sh)
#   make run             boot the ISO in QEMU
#
# Toolchain: i686-elf-gcc if available, else a multilib host gcc (`gcc -m32`).

.PHONY: all clean iso run

VIDEO_W ?= 1280
VIDEO_H ?= 1024

ifneq ($(shell command -v i686-elf-gcc 2>/dev/null),)
CC := i686-elf-gcc
AS := i686-elf-as
LD := i686-elf-gcc
LDFLAGS_EXTRA := -Wl,--build-id=none
else
CC := gcc -m32
AS := as --32
LD := gcc -m32
LDFLAGS_EXTRA := -no-pie -Wl,-m,elf_i386 -Wl,--build-id=none
endif

CFLAGS := -std=gnu99 -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin-printf \
          -O2 -g -Wall -Wextra -march=i686 -mno-sse -mno-sse2 -mno-mmx -mfpmath=387 \
          -fno-asynchronous-unwind-tables -nostdinc \
          -isystem $(shell $(CC) -print-file-name=include) \
          -Isrc/x86/include -Isrc/x86/libk/include -Isrc/quartz \
          -DVIDEO_W=$(VIDEO_W) -DVIDEO_H=$(VIDEO_H)

SRC_X86   := $(wildcard src/x86/*.c)
SRC_LIBK  := $(shell find src/x86/libk -name '*.c')
SRC_QUARTZ:= src/quartz/vm.c src/quartz/bus.c src/quartz/runtime.c src/quartz/disk.c src/quartz/host.c \
             src/quartz/font_vga.c
OBJS := build/boot.o $(patsubst %.c,build/%.o,$(SRC_X86) $(SRC_LIBK) $(SRC_QUARTZ))

all: build/quartz86.elf

build/boot.o: src/x86/boot.s
	@mkdir -p build
	@echo '[ASM] $<'
	@$(AS) --defsym VIDEO_W=$(VIDEO_W) --defsym VIDEO_H=$(VIDEO_H) $< -o $@

build/%.o: %.c
	@mkdir -p $(dir $@)
	@echo '[CC]  $<'
	@$(CC) $(CFLAGS) -c $< -o $@

build/quartz86.elf: $(OBJS) src/x86/linker.ld
	@echo '[LINK] $@'
	@$(LD) -T src/x86/linker.ld -o $@ -ffreestanding -nostdlib $(LDFLAGS_EXTRA) $(OBJS) -lgcc

iso: build/quartz86.elf
	@bash scripts/make-iso.sh

run: iso
	qemu-system-i386 -cdrom build/quartz86.iso -m 128 -serial stdio -vga std

clean:
	rm -rf build
