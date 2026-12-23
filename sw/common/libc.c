/*
 * libc.c — the few C-library routines the compiler may emit calls to even
 * with -ffreestanding (struct copies, array init), plus the default IRQ
 * handler.  There is no hosted C library on this target.
 */

#include <stddef.h>
#include <stdint.h>
#include "../hal/irq.h"

/* Keep the compiler from turning these loops back into calls to themselves. */
#define NO_LIBCALL __attribute__((optimize("no-tree-loop-distribute-patterns")))

NO_LIBCALL void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--) *d++ = *s++;
    return dst;
}

NO_LIBCALL void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d < s) { while (n--) *d++ = *s++; }
    else       { d += n; s += n; while (n--) *--d = *--s; }
    return dst;
}

NO_LIBCALL void *memset(void *dst, int c, size_t n) {
    unsigned char *d = dst;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}

NO_LIBCALL int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y) return *x - *y;
    return 0;
}

/* Default: an interrupt nobody asked for masks all lines and returns. */
__attribute__((weak)) void irq_handler(uint32_t pending) {
    (void)pending;
    irq_set_mask(~0u);
}
