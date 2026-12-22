OUTPUT_ARCH(powerpc:common)
ENTRY(agent_frame)
SECTIONS {
    . = 0x935D1000;                 /* REGION + R_AGENT */
    .text : {
        *(.text .text.*)
        *(.rodata .rodata.* .sdata .sdata.* .sdata2 .sdata2.* .data .data.*)
        . = ALIGN(4);
    }
    .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
    /DISCARD/ : { *(.comment) *(.note.*) *(.eh_frame*) *(.gnu.attributes) }
}
ASSERT(SIZEOF(.bss) == 0, "no .bss: the agent's variables are in the region")
ASSERT(SIZEOF(.text) <= 0x2000, "the agent is bigger than AGENT_MAX")
