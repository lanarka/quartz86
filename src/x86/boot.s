.section .note.GNU-stack,"",@progbits
/* quartz86 boot stub - Multiboot 1 (https://www.gnu.org/software/grub/manual/multiboot/multiboot.html)
 *
 * GRUB loads this ELF at 1 MiB, sets up a linear framebuffer (we ask for VIDEO_W x VIDEO_H x 32
 * below) and jumps to _start in 32-bit protected mode with eax = magic, ebx = &multiboot_info.
 */
.set ALIGN,     1<<0
.set MEMINFO,   1<<1
.set VIDEOMODE, 1<<2
.set FLAGS,     ALIGN | MEMINFO | VIDEOMODE
.set MAGIC,     0x1BADB002
.set CHECKSUM,  -(MAGIC + FLAGS)

.section .multiboot,"a"
.align 4
.long MAGIC
.long FLAGS
.long CHECKSUM
.long 0, 0, 0, 0, 0          /* header_addr .. entry_addr: unused for ELF images */
.long 0                      /* mode_type: 0 = linear graphics */
.long VIDEO_W
.long VIDEO_H
.long 32

.section .bss
.align 16
stack_bottom:
.skip 65536
stack_top:

.section .rodata
fpu_cw: .word 0x027F         /* x87: 53-bit mantissa (IEEE double), round-to-nearest, all exceptions masked */

.section .text
.global _start
.type _start, @function
_start:
    cli
    cld
    mov $stack_top, %esp
    pushl $0
    popfl                    /* clean EFLAGS */
    fninit
    fldcw fpu_cw
    pushl %ebx               /* arg 2: multiboot_info_t * */
    pushl %eax               /* arg 1: magic */
    call kernel_main
    cli
1:  hlt
    jmp 1b
.size _start, . - _start

.global flush_gdt
.extern gdt_ptr
flush_gdt:
    lgdt gdt_ptr
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    mov %ax, %ss
    ljmp $0x08, $1f
1:  ret

/* ---- CPU exceptions: build an exc_frame_t and never return ------------------------------ */
.extern exception_handler
.macro EXC_NOERR n
.global isr_stub_\n
isr_stub_\n:
    pushl $0
    pushl $\n
    jmp exc_common
.endm
.macro EXC_ERR n
.global isr_stub_\n
isr_stub_\n:
    pushl $\n
    jmp exc_common
.endm
exc_common:
    pusha
    pushl %esp
    call exception_handler
    cli
1:  hlt
    jmp 1b

EXC_NOERR 0
EXC_NOERR 1
EXC_NOERR 2
EXC_NOERR 3
EXC_NOERR 4
EXC_NOERR 5
EXC_NOERR 6
EXC_NOERR 7
EXC_ERR   8
EXC_NOERR 9
EXC_ERR   10
EXC_ERR   11
EXC_ERR   12
EXC_ERR   13
EXC_ERR   14
EXC_NOERR 15
EXC_NOERR 16
EXC_ERR   17
EXC_NOERR 18
EXC_NOERR 19
EXC_NOERR 20
EXC_NOERR 21
EXC_NOERR 22
EXC_NOERR 23
EXC_NOERR 24
EXC_NOERR 25
EXC_NOERR 26
EXC_NOERR 27
EXC_NOERR 28
EXC_NOERR 29
EXC_NOERR 30
EXC_NOERR 31

/* ---- hardware IRQs 0..15 (remapped to vectors 32..47) ------------------------------------ */
.extern irq_dispatch
.macro IRQ_STUB n
.global irq_stub_\n
irq_stub_\n:
    pusha
    pushl $\n
    call irq_dispatch
    addl $4, %esp
    popa
    iret
.endm
IRQ_STUB 0
IRQ_STUB 1
IRQ_STUB 2
IRQ_STUB 3
IRQ_STUB 4
IRQ_STUB 5
IRQ_STUB 6
IRQ_STUB 7
IRQ_STUB 8
IRQ_STUB 9
IRQ_STUB 10
IRQ_STUB 11
IRQ_STUB 12
IRQ_STUB 13
IRQ_STUB 14
IRQ_STUB 15

.section .rodata
.global isr_stub_table
isr_stub_table:
.irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    .long isr_stub_\n
.endr
.irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    .long irq_stub_\n
.endr
