#ifndef HAL_TIMER_H
#define HAL_TIMER_H

#include "../common/memory_map.h"

/* Read the shared 64-bit MTIME counter (low 32 bits only — sufficient for delays). */
static inline uint32_t timer_mtime_lo(void) {
    return MMIO32(TIMER_MTIME_LO(0));
}

/* Set a one-shot deadline for core N (cycles from now). */
static inline void timer_set_deadline(unsigned n, uint32_t cycles_from_now) {
    uint32_t now = MMIO32(TIMER_MTIME_LO(n));
    MMIO32(TIMER_CMP_LO(n)) = now + cycles_from_now;
    MMIO32(TIMER_CMP_HI(n)) = 0u;
}

/* Disarm timer for core N (set compare to max so IRQ never fires). */
static inline void timer_disarm(unsigned n) {
    MMIO32(TIMER_CMP_LO(n)) = 0xFFFFFFFFu;
    MMIO32(TIMER_CMP_HI(n)) = 0xFFFFFFFFu;
}

/* Busy-wait for approximately `cycles` clock cycles using MTIME. */
static inline void timer_delay(uint32_t cycles) {
    uint32_t start = MMIO32(TIMER_MTIME_LO(0));
    while ((MMIO32(TIMER_MTIME_LO(0)) - start) < cycles)
        ;
}

#endif /* HAL_TIMER_H */
