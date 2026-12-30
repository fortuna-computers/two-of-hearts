/* One of the kernel's tests for the board: all in one piece, at the address that the kernel gave. The functions of
 * the kernel come from its own file (scripts/pc_link/nano_link.py). */
ENTRY(test_entry)
SECTIONS
{
    . = TEST_ADDRESS;
    .test : {
        *(.text.test_entry) /* first: the kernel jumps to the start */
        *(.text .text.* .iram1 .iram1.*)
        *(.rodata .rodata.* .srodata .srodata.* .programs)
        . = ALIGN(128);
        *(.data .data.* .sdata .sdata.* .dram1 .dram1.*)
        . = ALIGN(16);
    }
    test_file_end = .;
    .variables (NOLOAD) : {
        *(.bss .bss.* .sbss .sbss.* COMMON)
        . = ALIGN(128);
    }
    test_end_address = .;
    /DISCARD/ : { *(.eh_frame .eh_frame.*) }
}
