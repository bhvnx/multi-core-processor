/*
 * hello/main.c — SMP "hello" demo for the 4-core PicoRV32 system
 *
 * Each core acquires the UART spinlock (lock 0), prints its ID, and
 * releases the lock. Output in simulation should be:
 *
 *   Core 0: hello from core 0
 *   Core 1: hello from core 1
 *   Core 2: hello from core 2
 *   Core 3: hello from core 3
 *
 * (order may vary with round-robin arbitration, but lines never interleave)
 */

#include "../../common/memory_map.h"
#include "../../hal/uart.h"
#include "../../hal/spinlock.h"

#define UART_LOCK   0u   /* spinlock index reserved for UART serialisation */

void main(void) {
    uint32_t id = core_id();

    spinlock_acquire(UART_LOCK);

    /*
     * String literals live in ISRAM (.rodata -> .text) and are not
     * reachable via the data bus in this Harvard architecture.
     * Drive every character directly so no load from ISRAM is needed.
     */
    uart_putc('C'); uart_putc('o'); uart_putc('r'); uart_putc('e'); uart_putc(' ');
    uart_putu(id);
    uart_putc(':'); uart_putc(' ');
    uart_putc('h'); uart_putc('e'); uart_putc('l'); uart_putc('l'); uart_putc('o');
    uart_putc(' '); uart_putc('f'); uart_putc('r'); uart_putc('o'); uart_putc('m');
    uart_putc(' '); uart_putc('c'); uart_putc('o'); uart_putc('r'); uart_putc('e');
    uart_putc(' ');
    uart_putu(id);
    uart_putc('\r'); uart_putc('\n');

    spinlock_release(UART_LOCK);

    /* Done — spin forever */
    while (1)
        ;
}
