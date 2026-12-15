/* Multiboot1 + 32-to-64 higher-half paging trampoline for Victorios Phase 1 QEMU test. */

.set MB_MAGIC,    0x1BADB002
.set MB_FLAGS,    0x00000003
.set MB_CHECKSUM, -(MB_MAGIC + MB_FLAGS)

.section .multiboot, "a"
.align 4
    .long MB_MAGIC
    .long MB_FLAGS
    .long MB_CHECKSUM

.section .boot.bss, "aw", @nobits
.align 4096
boot_pml4:
    .skip 4096
boot_pdpt_low:
    .skip 4096
boot_pdpt_high:
    .skip 4096
boot_pd:
    .skip 4096

.section .boot.rodata, "a"
.align 16
boot_gdt:
    .quad 0x0000000000000000
    .quad 0x00AF9A000000FFFF
    .quad 0x00CF92000000FFFF
boot_gdt_end:

boot_gdt_ptr:
    .word boot_gdt_end - boot_gdt - 1
    .long boot_gdt

.section .boot.text, "ax"
.code32
.globl _start
.type _start, @function
_start:
    cli
    cld

    /* Zero bootstrap page tables (16 KiB = 4096 dwords). */
    movl $boot_pml4, %edi
    xorl %eax, %eax
    movl $4096, %ecx
    rep stosl

    /* Map PML4[0] (identity) and PML4[511] (0xFFFFFFFF80000000 higher-half). */
    movl $boot_pdpt_low, %eax
    orl  $0x03, %eax
    movl %eax, boot_pml4

    movl $boot_pdpt_high, %eax
    orl  $0x03, %eax
    movl %eax, boot_pml4 + 511 * 8

    /* Map PDPT_low[0] and PDPT_high[510] to boot_pd. */
    movl $boot_pd, %eax
    orl  $0x03, %eax
    movl %eax, boot_pdpt_low
    movl %eax, boot_pdpt_high + 510 * 8

    /* Map first 4 MiB physical memory using two 2 MiB huge pages. */
    movl $0x00000083, boot_pd + 0
    movl $0x00200083, boot_pd + 8

    /* Load CR3 with physical PML4 base. */
    movl $boot_pml4, %eax
    movl %eax, %cr3

    /* Enable PAE (CR4 bit 5). */
    movl %cr4, %eax
    orl  $(1 << 5), %eax
    movl %eax, %cr4

    /* Enable Long Mode (IA32_EFER.LME, bit 8 of MSR 0xC0000080). */
    movl $0xC0000080, %ecx
    rdmsr
    orl  $(1 << 8), %eax
    wrmsr

    /* Enable paging (CR0.PG bit 31 | CR0.PE bit 0). */
    movl %cr0, %eax
    orl  $0x80000001, %eax
    movl %eax, %cr0

    lgdt boot_gdt_ptr
    ljmp $0x08, $long_mode_low

.code64
long_mode_low:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs

    movabs $higher_half_entry, %rax
    jmp  *%rax

.section .text, "ax"
.code64
.extern kernel_main
higher_half_entry:
    movabs $higher_stack_top, %rsp
    andq $-16, %rsp
    xorq %rbp, %rbp
    call kernel_main

1:
    cli
    hlt
    jmp 1b

.section .bss, "aw", @nobits
.align 16
higher_stack_bottom:
    .skip 16384
higher_stack_top:
