#ifndef HAL_IRQ_H
#define HAL_IRQ_H

#include "../common/memory_map.h"

/*
 * PicoRV32 interrupt control. The core has its own mask register, set with
 * the custom maskirq instruction: a 1 bit MASKS that IRQ. All IRQs are
 * masked after reset, so firmware must enable the ones it handles.
 */

/* Write the IRQ mask (1 = masked). Returns the previous mask. */
static inline uint32_t irq_set_mask(uint32_t mask) {
    uint32_t old;
    __asm__ volatile (".insn r 0x0b, 0, 3, %0, %1, x0" : "=r"(old) : "r"(mask));
    return old;
}

/* Enable exactly the IRQs in 'bits' (bit N = IRQ[N]); mask all others. */
static inline void irq_enable_only(uint32_t bits) {
    irq_set_mask(~bits);
}

static inline void irq_disable_all(void) {
    irq_set_mask(0xFFFFFFFFu);
}

/* Called from _irq_entry with the bitmask of pending IRQs. */
void irq_dispatch(uint32_t pending);

/*
 * Per-source handlers. Defaults are empty weak stubs; define a function with
 * the same name in application code to override one.
 *
 * A handler must service its device (e.g. drain the UART RX FIFO) before
 * returning, so the level-sensitive line drops. It must NOT ack the PLIC:
 * irq_dispatch() reads CLAIM, calls the handler for that source ID, then
 * writes the ID back to CLAIM. The timer handler (IRQ[0], not a PLIC source)
 * clears its own condition, e.g. by moving MTIMECMP.
 */
void irq_timer_handler(void);
void irq_uart_rx_handler(void);
void irq_uart_tx_handler(void);

#endif /* HAL_IRQ_H */
