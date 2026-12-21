/*
 * startup.S — Reset handler for PicoRV32 RV32IM multi-core
 *
 * Executed by all 4 cores from address 0x0 (ISRAM word 0).
 *
 * Actions:
 *   1. Set stack pointer per core ID read from 0xFFFF_FFFC.
 *      Core N gets the top of its 4 KB ISRAM quarter:
 *        Core 0 → sp = 0x1000  (top of first  4 KB)
 *        Core 1 → sp = 0x2000
 *        Core 2 → sp = 0x3000
 *        Core 3 → sp = 0x4000
 *   2. Core 0 copies .data from ISRAM LMA to DSRAM VMA.
 *   3. Core 0 zeroes .bss in DSRAM.
 *   4. All cores call main().
 *   5. main() should not return; spin on trap if it does.
 *
 * Vector layout (PicoRV32 PROGADDR_RESET = 0x00, PROGADDR_IRQ = 0x10):
 *   0x00  j _reset       reset vector
 *   0x10  j _irq_entry   interrupt vector
 * The reset code itself lives after the vector at 0x10, so it cannot
 * run straight through into the interrupt vector.
 */

    .section .text.start
    .global _start
    .type   _start, @function

_start:
    j       _reset                  /* 0x00: reset vector */

    .org    0x10
_irq_vector:
    j       _irq_entry              /* 0x10: interrupt vector */

_reset:
    /* ------------------------------------------------------------------ */
    /* 1. Set stack pointer from Core ID register (0xFFFF_FFFC)            */
    /*    sp = (core_id + 1) * 0x1000                                      */
    /* ------------------------------------------------------------------ */
    li      t0, 0xFFFFFFFC          /* Core ID register address */
    lw      t1, 0(t0)               /* t1 = core_id (0-3) */
    addi    t1, t1, 1               /* t1 = core_id + 1 */
    li      t2, 0x1000              /* 4 KB per core */
    mul     sp, t1, t2              /* sp = (core_id+1) * 0x1000 */

    /* ------------------------------------------------------------------ */
    /* 2 & 3. Only Core 0 initialises .data and .bss                      */
    /* Other cores wait until Core 0 sets the init_done flag in DSRAM.    */
    /* ------------------------------------------------------------------ */
    li      t0, 0xFFFFFFFC
    lw      t1, 0(t0)               /* re-read core_id */
    bnez    t1, .wait_init          /* non-zero cores wait */

    /* Core 0: copy .data from LMA → VMA */
    la      a0, _data_load          /* LMA (source in ISRAM after .text) */
    la      a1, _data_start         /* VMA start (DSRAM) */
    la      a2, _data_end           /* VMA end */
.copy_data:
    bge     a1, a2, .zero_bss
    lw      t0, 0(a0)
    sw      t0, 0(a1)
    addi    a0, a0, 4
    addi    a1, a1, 4
    j       .copy_data

    /* Core 0: zero .bss */
.zero_bss:
    la      a0, _bss_start
    la      a1, _bss_end
.zero_loop:
    bge     a0, a1, .signal_done
    sw      zero, 0(a0)
    addi    a0, a0, 4
    j       .zero_loop

    /* Core 0: write init_done flag at _bss_end (first word after bss) */
.signal_done:
    la      t0, _init_done_flag
    li      t1, 1
    sw      t1, 0(t0)
    j       .call_main

    /* Non-zero cores: spin until Core 0 writes the flag */
.wait_init:
    la      t0, _init_done_flag
.spin:
    lw      t1, 0(t0)
    beqz    t1, .spin

.call_main:
    /* Clear all registers before entering C */
    li      ra, 0
    li      a0, 0
    li      a1, 0
    li      a2, 0
    li      a3, 0
    li      a4, 0
    li      a5, 0
    call    main

    /* main() returned — spin forever */
.hang:
    j       .hang

    .size _start, . - _start

    /* ------------------------------------------------------------------ */
    /* Interrupt entry                                                     */
    /*                                                                     */
    /* PicoRV32 does not save any registers on an IRQ. On entry:           */
    /*   q0 = return address, q1 = bitmask of pending IRQs                 */
    /* Interrupts stay blocked until retirq. Only caller-saved registers   */
    /* are stacked; the C dispatcher preserves the callee-saved ones.      */
    /* ------------------------------------------------------------------ */
    .text
    .global _irq_entry
    .type   _irq_entry, @function
_irq_entry:
    addi    sp, sp, -64
    sw      ra,  0(sp)
    sw      t0,  4(sp)
    sw      t1,  8(sp)
    sw      t2, 12(sp)
    sw      a0, 16(sp)
    sw      a1, 20(sp)
    sw      a2, 24(sp)
    sw      a3, 28(sp)
    sw      a4, 32(sp)
    sw      a5, 36(sp)
    sw      a6, 40(sp)
    sw      a7, 44(sp)
    sw      t3, 48(sp)
    sw      t4, 52(sp)
    sw      t5, 56(sp)
    sw      t6, 60(sp)

    .insn r 0x0b, 0, 0, a0, x1, x0  /* getq a0, q1 : pending IRQ bitmask */
    call    irq_dispatch            /* void irq_dispatch(uint32_t pending) */

    lw      ra,  0(sp)
    lw      t0,  4(sp)
    lw      t1,  8(sp)
    lw      t2, 12(sp)
    lw      a0, 16(sp)
    lw      a1, 20(sp)
    lw      a2, 24(sp)
    lw      a3, 28(sp)
    lw      a4, 32(sp)
    lw      a5, 36(sp)
    lw      a6, 40(sp)
    lw      a7, 44(sp)
    lw      t3, 48(sp)
    lw      t4, 52(sp)
    lw      t5, 56(sp)
    lw      t6, 60(sp)
    addi    sp, sp, 64

    .insn r 0x0b, 0, 2, x0, x0, x0  /* retirq : return to q0, re-enable IRQs */
    .size _irq_entry, . - _irq_entry

    /* ------------------------------------------------------------------ */
    /* Synchronisation flag in .bss (zeroed by Core 0 bss-clear, then set */
    /* ------------------------------------------------------------------ */
    .section .bss
    .align  2
_init_done_flag:
    .word   0
