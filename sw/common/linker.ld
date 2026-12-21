/*
 * linker.ld — Bare-metal linker script for PicoRV32 RV32IM multi-core
 *
 * Memory layout:
 *   ISRAM  0x00000000  16 KB per core (private instruction SRAM)
 *   DSRAM  0x00000000  64 KB shared data SRAM (data bus, via arbiter)
 *
 * PicoRV32 routes mem_instr=1 fetches to private ISRAM, mem_instr=0
 * data accesses to the shared bus. Text lives in ISRAM; data/bss/stack
 * live in DSRAM. The linker script places both at their respective bases
 * since the two address spaces are physically separate.
 *
 * Stack: each core uses a fixed 4 KB region at the top of its ISRAM
 * quarter. startup.S sets sp from the CORE_ID register (0xFFFF_FFFC).
 * Stack is NOT in this script — startup.S sets sp explicitly.
 */

ENTRY(_start)

MEMORY {
    ISRAM (rx)  : ORIGIN = 0x00000000, LENGTH = 16K
    /* The first 16 KB of DSRAM holds the four 4 KB per-core stacks */
    DSRAM (rwx) : ORIGIN = 0x00004000, LENGTH = 48K
}

SECTIONS {
    /* ------------------------------------------------------------------ */
    /* Code — goes to ISRAM via instruction bus                            */
    /* ------------------------------------------------------------------ */
    .text : {
        KEEP(*(.text.start))   /* startup.S _start must be at word 0 */
        *(.text .text.*)
        *(.rodata .rodata.*)
    } > ISRAM

    _text_end = .;

    /* ------------------------------------------------------------------ */
    /* Initialised data — LMA in ISRAM (load), VMA in DSRAM (run)         */
    /* startup.S copies _data_load .. _data_end to DSRAM before main()    */
    /* ------------------------------------------------------------------ */
    .data : AT(_text_end) {
        _data_start = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        _data_end = .;
    } > DSRAM

    _data_load = LOADADDR(.data);

    /* ------------------------------------------------------------------ */
    /* Zero-initialised data — in DSRAM, zeroed by startup.S              */
    /* ------------------------------------------------------------------ */
    .bss : {
        _bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        _bss_end = .;
    } > DSRAM

    /* ------------------------------------------------------------------ */
    /* Discard everything the C library might pull in                      */
    /* ------------------------------------------------------------------ */
    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }
}
