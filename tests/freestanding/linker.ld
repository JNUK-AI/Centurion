/* Linker script for higher-half x86-64 Victorios Phase 1 boot verification. */
ENTRY(_start)

KERNEL_VMA = 0xFFFFFFFF80000000;
PHYS_BASE  = 0x00100000;

PHDRS
{
    boot   PT_LOAD FLAGS(7);
    kernel PT_LOAD FLAGS(7);
}

SECTIONS
{
    . = PHYS_BASE;

    .boot : AT(PHYS_BASE)
    {
        *(.multiboot)
        *(.boot.text*)
        *(.boot.rodata*)
    } :boot

    .boot.bss ALIGN(4K) (NOLOAD) : AT(ADDR(.boot.bss))
    {
        *(.boot.bss*)
    } :boot

    . = ALIGN(4K);
    _boot_phys_end = .;

    . = KERNEL_VMA + _boot_phys_end;

    .text ALIGN(4K) : AT(ADDR(.text) - KERNEL_VMA)
    {
        *(.text*)
    } :kernel

    .rodata ALIGN(4K) : AT(ADDR(.rodata) - KERNEL_VMA)
    {
        *(.rodata*)
    } :kernel

    .data ALIGN(4K) : AT(ADDR(.data) - KERNEL_VMA)
    {
        *(.data*)
    } :kernel

    .bss ALIGN(4K) (NOLOAD) : AT(ADDR(.bss) - KERNEL_VMA)
    {
        *(.bss*)
        *(COMMON)
    } :kernel

    /DISCARD/ :
    {
        *(.note*)
        *(.eh_frame*)
        *(.comment*)
    }
}
