#ifndef HAL_UART_H
#define HAL_UART_H

#include "../common/memory_map.h"

/* Block until TX FIFO is ready, then send one byte. */
static inline void uart_putc(char c) {
    while (!(MMIO32(UART_STATUS) & UART_TX_READY))
        ;
    MMIO32(UART_TX_DATA) = (uint32_t)(unsigned char)c;
}

/* Pop one received byte if available. Returns 1 and stores it, else 0. */
static inline int uart_rx_pop(uint8_t *out) {
    uint32_t v = MMIO32(UART_RX_DATA);
    if (!(v & UART_RX_VALID))
        return 0;
    *out = (uint8_t)v;
    return 1;
}

/* Raise IRQ[2] whenever the RX FIFO holds data. */
static inline void uart_rx_irq_enable(void) {
    MMIO32(UART_IRQ_EN) |= UART_IRQ_EN_RX;
}

/* Send a null-terminated string. */
static inline void uart_puts(const char *s) {
    while (*s)
        uart_putc(*s++);
}

/* Send a small unsigned decimal (0–9999). */
static inline void uart_putu(unsigned v) {
    char buf[5];
    int i = 0;
    if (v == 0) { uart_putc('0'); return; }
    while (v && i < 5) { buf[i++] = '0' + (v % 10); v /= 10; }
    while (i--) uart_putc(buf[i]);
}

#endif /* HAL_UART_H */
