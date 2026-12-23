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

/*
 * Optional per-source dispatcher (sw/common/irq.c). Add ../../common/irq.c to
 * SRCS to get an irq_handler() that routes IRQ[0] (timer) and the PLIC
 * sources (UART RX/TX) to the hooks below; define any of them in your program
 * to override the empty weak default.
 *
 * A hook must service its device (e.g. drain the UART RX FIFO) before
 * returning, so the level-sensitive line drops. It must NOT ack the PLIC:
 * the dispatcher reads CLAIM, calls the hook for that source ID, then writes
 * the ID back to CLAIM. The timer hook (IRQ[0], not a PLIC source) clears its
 * own condition, e.g. by moving MTIMECMP.
 */
void irq_timer_handler(void);
void irq_uart_rx_handler(void);
void irq_uart_tx_handler(void);

#endif /* HAL_IRQ_H */
