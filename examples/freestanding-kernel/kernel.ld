OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

SECTIONS
{
    . = 0xffffffff80000000;
    .text : ALIGN(16) { *(.text*) }
    . = ALIGN(0x1000);
    .rodata : ALIGN(16) { *(.rodata*) }
    . = ALIGN(0x1000);
    .data : ALIGN(16) { *(.data*) }
    . = ALIGN(0x1000);
    .bss : ALIGN(16) { *(COMMON) *(.bss*) }
}
