/*
 * uart_echo — interrupt-driven UART echo (exercises IRQ[2], UART RX).
 *
 * Core 0 enables the UART RX interrupt. The handler drains the RX FIFO
 * into a ring buffer; the main loop pops bytes and transmits them back.
 * Cores 1-3 idle.
 *
 * Prints '>' once the interrupt is armed so a host knows it can send.
 */

#include "memory_map.h"
#include "irq.h"
#include "plic.h"
#include "uart.h"

#define RX_BUF_SIZE 16u   /* power of two */

static volatile uint8_t  rx_buf[RX_BUF_SIZE];
static volatile unsigned rx_head;   /* written by the handler */
static volatile unsigned rx_tail;   /* written by main */

/* Drain first, then ack: the UART line stays high while the FIFO has data,
 * and the PLIC would just latch it again. Finding the FIFO empty is fine. */
void irq_uart_rx_handler(void) {
    uint8_t c;
    while (uart_rx_pop(&c)) {
        unsigned next = (rx_head + 1u) & (RX_BUF_SIZE - 1u);
        if (next != rx_tail) {
            rx_buf[rx_head] = c;
            rx_head = next;
        }
    }
    plic_ack(core_id(), PLIC_SRC_UART_RX);
}

int main(void) {
    if (core_id() != 0)
        for (;;) ;

    plic_enable(0, PLIC_SRC_UART_RX);
    uart_rx_irq_enable();
    irq_enable_only(1u << IRQ_UART_RX);

    uart_putc('>');

    for (;;) {
        if (rx_tail != rx_head) {
            uint8_t c = rx_buf[rx_tail];
            rx_tail = (rx_tail + 1u) & (RX_BUF_SIZE - 1u);
            uart_putc((char)c);
        }
    }
}
