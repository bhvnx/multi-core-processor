/*
 * jl_data/main.c — JTAG-loader test program (TC-12.4, TC-12.7, TC-B3.3)
 *
 * Exercises all three data sections, so it only works when the loader writes
 * the DSRAM image (<app>.dmem.bin at 0x4010) and core 0 zeroes .bss:
 *
 *   .rodata  banner string        printed verbatim
 *   .data    counter = 5          incremented once, printed -> "data 6"
 *   .bss     zeros[16]            must read back as 0 on every run
 *
 * Expected UART output (core 0 only):
 *
 *   jl_data rodata ok
 *   data 6
 *   bss ok
 *
 * zeros[] is dirtied at the end, so a reload that fails to re-zero .bss (or to
 * rewrite .data) prints "bss BAD" / "data 7" on the next run.
 */

#include "../../common/memory_map.h"
#include "../../hal/uart.h"

static const char banner[] = "jl_data rodata ok\r\n";   /* .rodata */
static unsigned   counter  = 5;                         /* .data   */
static unsigned   zeros[16];                            /* .bss    */

void main(void) {
    if (core_id() != 0)
        for (;;)
            ;

    uart_puts(banner);

    counter++;
    uart_puts("data ");
    uart_putu(counter);
    uart_puts("\r\n");

    unsigned bits = 0;
    for (int i = 0; i < 16; i++)
        bits |= zeros[i];
    uart_puts(bits == 0 ? "bss ok\r\n" : "bss BAD\r\n");

    zeros[3] = 0xDEADBEEFu;     /* leave dirt for the next load to clean */
    counter  = 99;

    for (;;)
        ;
}
