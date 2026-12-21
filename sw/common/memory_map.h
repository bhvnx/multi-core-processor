/*
 * memory_map.h — C mirror of rtl/memory_map.vh
 *
 * Keep in sync with the RTL header. All addresses are absolute.
 */

#ifndef MEMORY_MAP_H
#define MEMORY_MAP_H

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* DSRAM                                                               */
/* ------------------------------------------------------------------ */
#define MM_DSRAM_BASE       0x00000000u
#define MM_DSRAM_SIZE       0x00010000u   /* 64 KB */

/* ------------------------------------------------------------------ */
/* UART0  (base 0x1000_0000)                                           */
/* ------------------------------------------------------------------ */
#define MM_UART0_BASE       0x10000000u

#define UART_TX_DATA        (MM_UART0_BASE + 0x00u)
#define UART_RX_DATA        (MM_UART0_BASE + 0x04u)
#define UART_STATUS         (MM_UART0_BASE + 0x08u)
#define UART_BAUD_DIV       (MM_UART0_BASE + 0x0Cu)
#define UART_IRQ_EN         (MM_UART0_BASE + 0x10u)
#define UART_PARITY_CFG     (MM_UART0_BASE + 0x14u)

/* STATUS bits */
#define UART_TX_READY       (1u << 0)
#define UART_RX_AVAIL       (1u << 1)

/* RX_DATA read value: bit 31 = a byte was popped, bits [7:0] = the byte */
#define UART_RX_VALID       (1u << 31)

/* IRQ_EN bits (note: not the same order as the PLIC enable bits) */
#define UART_IRQ_EN_TX      (1u << 0)   /* TX FIFO empty */
#define UART_IRQ_EN_RX      (1u << 1)   /* RX FIFO has data */

/* ------------------------------------------------------------------ */
/* System timer  (base 0x1001_0000)                                    */
/* Per-core stride = 0x10; core N registers start at base + N*0x10    */
/* ------------------------------------------------------------------ */
#define MM_TIMER_BASE       0x10010000u
#define TIMER_CORE_STRIDE   0x10u

#define TIMER_MTIME_LO(n)   (MM_TIMER_BASE + (n)*TIMER_CORE_STRIDE + 0x00u)
#define TIMER_MTIME_HI(n)   (MM_TIMER_BASE + (n)*TIMER_CORE_STRIDE + 0x04u)
#define TIMER_CMP_LO(n)     (MM_TIMER_BASE + (n)*TIMER_CORE_STRIDE + 0x08u)
#define TIMER_CMP_HI(n)     (MM_TIMER_BASE + (n)*TIMER_CORE_STRIDE + 0x0Cu)

/* ------------------------------------------------------------------ */
/* Spinlock  (base 0x1002_0000)                                        */
/* Lock N at offset N*4; read = test-and-set, write 0 = release        */
/* ------------------------------------------------------------------ */
#define MM_SPINLOCK_BASE    0x10020000u
#define SPINLOCK_ADDR(n)    (MM_SPINLOCK_BASE + (n)*4u)

/* ------------------------------------------------------------------ */
/* PLIC  (base 0x1003_0000)                                            */
/* ------------------------------------------------------------------ */
#define MM_PLIC_BASE        0x10030000u

#define PLIC_PENDING        (MM_PLIC_BASE + 0x00u)
#define PLIC_ENABLE(core)   (MM_PLIC_BASE + 0x04u + (core)*4u)
#define PLIC_PRIORITY       (MM_PLIC_BASE + 0x14u)
#define PLIC_CLAIM(core)    (MM_PLIC_BASE + 0x18u + (core)*4u)

/* PLIC source IDs (0 is reserved: CLAIM value 0 means "none") */
#define PLIC_SRC_UART_RX    1u
#define PLIC_SRC_UART_TX    2u

/* PicoRV32 irq[] input numbers, as wired by plic.v */
#define IRQ_TIMER           0u
#define IRQ_UART_RX         2u
#define IRQ_UART_TX         3u

/* ------------------------------------------------------------------ */
/* Core ID register  (read-only, 0xFFFF_FFFC)                          */
/* ------------------------------------------------------------------ */
#define MM_CORE_ID          0xFFFFFFFCu

/* ------------------------------------------------------------------ */
/* Convenience accessor macros                                          */
/* ------------------------------------------------------------------ */
#define MMIO32(addr)        (*(volatile uint32_t *)(uintptr_t)(addr))

static inline uint32_t core_id(void) {
    return MMIO32(MM_CORE_ID);
}

#endif /* MEMORY_MAP_H */
