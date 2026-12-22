OUTPUT_ARCH(powerpc:common)
ENTRY(_start)
SECTIONS {
    . = 0;
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
        KEEP(*(.text.cfg))
        *(.rodata .rodata.* .sdata .sdata.* .data .data.*)
        . = ALIGN(8);
        stub_end = .;
    }
    .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
    /DISCARD/ : { *(.comment) *(.note.*) *(.eh_frame*) *(.gnu.attributes) }
}
ASSERT(SIZEOF(.bss) == 0, "no .bss: everything lives in the state block")
