/*
 * irq.c — C side of the interrupt path.
 *
 * _irq_entry (startup.S) saves registers and calls irq_dispatch() with the
 * core's pending-IRQ bitmask. The IRQ number alone selects the device:
 * the PLIC claim register cannot be used for UART RX (source 0 reads as
 * "none"), so dispatch is on the bitmask, not on plic_claim().
 *
 * No switch/jump tables here: .rodata is linked into instruction memory,
 * which the data bus cannot read.
 */

#include "irq.h"

__attribute__((weak)) void irq_timer_handler(void)   {}
__attribute__((weak)) void irq_uart_rx_handler(void) {}
__attribute__((weak)) void irq_uart_tx_handler(void) {}

void irq_dispatch(uint32_t pending) {
    if (pending & (1u << IRQ_TIMER))   irq_timer_handler();
    if (pending & (1u << IRQ_UART_RX)) irq_uart_rx_handler();
    if (pending & (1u << IRQ_UART_TX)) irq_uart_tx_handler();
}
