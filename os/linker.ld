/* RAM starts at 0x80000000, as on QEMU virt. */
OUTPUT_ARCH(riscv)
ENTRY(_start)

HEAP_SIZE = 1M;

SECTIONS
{
    . = 0x80000000;
    _image_start = .;
    .text   : { *(.text.boot) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.* .srodata .srodata.*) }
    . = ALIGN(16);
    .data   : { *(.data .data.* .sdata .sdata.*) }
    . = ALIGN(16);
    _bss_start = .;
    .bss    : { *(.bss .bss.* .sbss .sbss.* COMMON) }
    . = ALIGN(16);
    _bss_end = .;
    _image_end = .;
    . += 4096;          /* boot and trap stack */
    _stack_top = .;
    _heap_start = .;
    _heap_end = . + HEAP_SIZE;
    /DISCARD/ : { *(.eh_frame*) *(.comment) *(.note*) *(.riscv.attributes) }
}
