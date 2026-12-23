/*
 * irq.c — C side of the interrupt path (spec: docs/plic_spec.md §7).
 *
 * _irq_entry (startup.S) saves registers and calls irq_handler() with the
 * core's pending-IRQ bitmask. This file provides a strong irq_handler() that
 * overrides the mask-everything default in libc.c.
 *
 *   IRQ[0]  timer: wired straight from sys_timer, not a PLIC source, so it
 *           is dispatched from the bitmask and has no claim/ack.
 *   IRQ[2], IRQ[3]  UART RX/TX: PLIC sources. Read CLAIM; 0 means spurious
 *           (PicoRV32 latches the level, so a stale entry is possible);
 *           otherwise run the handler for that source ID, then write the ID
 *           back to CLAIM to acknowledge it.
 *
 * Handlers only service the device (e.g. drain the UART FIFO). The ack is
 * done here, after the handler returns, because the sources are level
 * sensitive and acking before the device is serviced would re-latch.
 *
 * No switch/jump tables here: .rodata is linked into instruction memory,
 * which the data bus cannot read.
 */

#include "irq.h"
#include "plic.h"

__attribute__((weak)) void irq_timer_handler(void)   {}
__attribute__((weak)) void irq_uart_rx_handler(void) {}
__attribute__((weak)) void irq_uart_tx_handler(void) {}

#define PLIC_IRQ_MASK ((1u << IRQ_UART_RX) | (1u << IRQ_UART_TX))

void irq_handler(uint32_t pending) {
    if (pending & (1u << IRQ_TIMER))
        irq_timer_handler();

    if (pending & PLIC_IRQ_MASK) {
        unsigned core = core_id();
        unsigned id   = plic_claim(core);

        if (id == 0)
            return;                         /* spurious */

        if (id == PLIC_SRC_UART_RX)
            irq_uart_rx_handler();
        else if (id == PLIC_SRC_UART_TX)
            irq_uart_tx_handler();

        plic_ack(core, id);
    }
}
