# Quartz86

**Quartz86** is QuartzVM running on bare metal. Same VM, same `.bin` images, same bus and instruction set — but there is no OS and no raylib: GRUB loads a tiny x86 kernel which draws the
Quartz screen straight into a linear framebuffer.

```
GRUB (Multiboot) -> quartz86.elf -> Quartz VM -> framebuffer / PS/2 / ATA / RTC / PC speaker
                      module 0 = program (.bin)    module N = optional RAM disk
```

## Quick start

```
make
make iso
make run
```

## Layout

```
src/quartz/   VM + bus (from Quartz), runtime.c (display/input), disk.c, host.c, generated font
src/x86/      kernel: boot.s, GDT/IDT/PIC/PIT, PS/2, ATA, RTC, framebuffer, heap, main loop
src/x86/libk/ freestanding libc (string, malloc, printf incl. %g, rand, fmod)
```

![Quartz](doc/screenshot.png)


### Related repositories

- QuartzVM [Quartz](https://github.com/lanarka/quartz)

- Meteor - Programming language for Quartz   [Meteor](https://github.com/lanarka/meteor)

