ENTRY(_start)

SECTIONS {
    . = 1M;

    /* The Multiboot header must sit within the first 8 KiB of the file: keep it first. */
    .text : {
        *(.multiboot)
        *(.text .text.*)
    }
    .rodata BLOCK(4K) : ALIGN(4K) {
        *(.rodata .rodata.*)
    }
    .data BLOCK(4K) : ALIGN(4K) {
        *(.data .data.*)
    }
    .bss BLOCK(4K) : ALIGN(4K) {
        *(COMMON)
        *(.bss .bss.*)
    }

    _kernel_end = ALIGN(4K);

    /DISCARD/ : { *(.note.*) *(.eh_frame*) *(.comment) }
}
