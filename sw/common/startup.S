/*
 * startup.S — Reset and interrupt entry for PicoRV32 RV32IM multi-core
 *
 * Memory layout (see linker.ld):
 *   0x00  reset vector  (PROGADDR_RESET)
 *   0x10  IRQ vector    (PROGADDR_IRQ)
 *
 * Boot protocol (HW/FW spec 3.4), identical image on all four cores:
 *   1. Every core reads its ID from 0xFFFF_FFFC and sets
 *        sp = (id + 1) * 0x1000   (stacks live in DSRAM 0x0000-0x3FFF).
 *   2. Cores 1-3 spin on their launch flag at 0x4000 + id*4 (DSRAM).
 *   3. Core 0 zeroes .bss, then writes 1 to flags 1..3 and runs.
 *   4. All cores call main().
 * The loader clears the flags before releasing reset, so a re-run never sees
 * a stale "go".  .data/.rodata are not copied: the loader writes them.
 *
 * Interrupts: all IRQs are masked at reset.  A program enables them with
 * irq_set_mask() (hal/irq.h); the handler below saves the caller-saved
 * registers, calls irq_handler(pending_mask) and returns with retirq.
 */

#define LAUNCH_FLAGS    0x4000

/* PicoRV32 custom instructions (opcode custom0 = 0x0B, funct7 selects op) */
#define getq(rd, qs)    .insn r 0x0B, 4, 0, rd, qs, x0
#define retirq          .insn r 0x0B, 0, 2, x0, x0, x0

    .section .text.start
    .global _start
    .type   _start, @function
    .option norvc

_start:
    j       _reset                      /* 0x00 */

    .balign 16                          /* 0x10 — IRQ vector */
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

    getq(a0, x1)                        /* a0 = q1 = pending IRQ bitmask */
    call    irq_handler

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
    retirq                              /* resume at q0 */

_reset:
    .option push
    .option norelax
    la      gp, __global_pointer$
    .option pop

    /* sp = (core_id + 1) * 0x1000 */
    li      t0, 0xFFFFFFFC
    lw      s0, 0(t0)                   /* s0 = core_id */
    addi    t1, s0, 1
    li      t2, 0x1000
    mul     sp, t1, t2

    bnez    s0, .wait_launch

    /* Core 0: zero .bss, then release the other cores */
    la      a0, _bss_start
    la      a1, _bss_end
.zero_bss:
    bgeu    a0, a1, .launch
    sw      zero, 0(a0)
    addi    a0, a0, 4
    j       .zero_bss

.launch:
    li      t0, LAUNCH_FLAGS
    li      t1, 1
    sw      t1, 4(t0)
    sw      t1, 8(t0)
    sw      t1, 12(t0)
    j       .call_main

    /* Cores 1-3: wait for flag[id] */
.wait_launch:
    slli    t0, s0, 2
    li      t1, LAUNCH_FLAGS
    add     t0, t0, t1
.spin:
    lw      t1, 0(t0)
    beqz    t1, .spin

.call_main:
    li      ra, 0
    li      a0, 0
    li      a1, 0
    li      a2, 0
    li      a3, 0
    li      a4, 0
    li      a5, 0
    call    main

.hang:
    j       .hang

    .size _start, . - _start
