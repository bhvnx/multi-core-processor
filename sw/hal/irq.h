#ifndef HAL_IRQ_H
#define HAL_IRQ_H

#include <stdint.h>

/*
 * PicoRV32 interrupt control.  The core has 32 IRQ lines; a 1 bit in the mask
 * DISABLES that line.  All lines are masked at reset.
 *
 * Line assignment is in the HW/FW interface spec (section 3.3): IRQ[0] is the
 * per-core timer match; the UART lines come through the PLIC.
 *
 * Define void irq_handler(uint32_t pending) in your program; startup.S calls
 * it with the bitmask of lines that fired.  The default (in libc.c) masks
 * everything so an unexpected interrupt cannot hang the core.
 */

/* maskirq: write new mask, return the previous one. */
static inline uint32_t irq_set_mask(uint32_t mask) {
    uint32_t old;
    __asm__ volatile (".insn r 0x0B, 0, 3, %0, %1, x0"
                      : "=r"(old) : "r"(mask) : "memory");
    return old;
}

static inline void irq_enable_line(unsigned n)  { irq_set_mask(irq_set_mask(~0u) & ~(1u << n)); }
static inline void irq_disable_line(unsigned n) { irq_set_mask(irq_set_mask(~0u) |  (1u << n)); }

void irq_handler(uint32_t pending);

#endif /* HAL_IRQ_H */
