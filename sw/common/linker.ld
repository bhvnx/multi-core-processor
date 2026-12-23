/*
 * linker.ld — Bare-metal linker script for PicoRV32 RV32IM multi-core
 *
 * The cores are Harvard: instruction fetches (mem_instr = 1) go to a private
 * 16 KB ISRAM per core, everything else goes to the shared 64 KB DSRAM or to
 * peripherals.  Code cannot be read as data, so:
 *
 *   ISRAM  0x00000000  .text only (identical image loaded into all 4 cores)
 *   DSRAM  0x00000000  0x0000-0x3FFF  per-core stacks, 4 KB each (startup.S)
 *                      0x4000-0x400F  core launch flags (HW/FW spec 3.4)
 *                      0x4010-...     .data (incl. .rodata), then .bss
 *
 * .rodata and .data are not copied at boot.  The JTAG loader (sw/tools/load.tcl)
 * writes the DSRAM image (<app>.dmem.bin) straight to 0x4010 while the cores
 * are held in reset.  Consequently initialised data and constants only exist
 * when the program is loaded that way; an ISRAM-only image (ISRAM_INIT_FILE)
 * is limited to programs with no .rodata/.data.
 */

ENTRY(_start)

MEMORY {
    ISRAM (rx)  : ORIGIN = 0x00000000, LENGTH = 16K
    DSRAM (rwx) : ORIGIN = 0x00004010, LENGTH = 64K - 0x4010
}

SECTIONS {
    /* ------------------------------------------------------------------ */
    /* Code — ISRAM.  Reset vector at 0x00, IRQ vector at 0x10 (startup.S) */
    /* ------------------------------------------------------------------ */
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
    } > ISRAM

    /* ------------------------------------------------------------------ */
    /* Constants and initialised data — DSRAM, image written by the loader */
    /* ------------------------------------------------------------------ */
    .data : {
        *(.rodata .rodata.* .srodata .srodata.*)
        *(.data .data.* .sdata .sdata.*)
        . = ALIGN(4);
    } > DSRAM

    /* gp-relative addressing window (startup.S loads gp with this) */
    __global_pointer$ = ADDR(.data) + 0x800;

    /* ------------------------------------------------------------------ */
    /* Zero-initialised data — DSRAM, zeroed by core 0 in startup.S        */
    /* ------------------------------------------------------------------ */
    .bss (NOLOAD) : {
        . = ALIGN(4);
        _bss_start = .;
        *(.sbss .sbss.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } > DSRAM

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.riscv.attributes)
    }
}
