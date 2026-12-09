#ifndef HAL_PLIC_H
#define HAL_PLIC_H

#include "../common/memory_map.h"

/* Enable one interrupt source for a given core. */
static inline void plic_enable(unsigned core, unsigned src) {
    MMIO32(PLIC_ENABLE(core)) |= (1u << src);
}

/* Disable one interrupt source for a given core. */
static inline void plic_disable(unsigned core, unsigned src) {
    MMIO32(PLIC_ENABLE(core)) &= ~(1u << src);
}

/* Read and claim the highest-priority pending+enabled source for core.
   Returns source ID (0-7), or 0xFF if none. */
static inline unsigned plic_claim(unsigned core) {
    uint32_t id = MMIO32(PLIC_CLAIM(core));
    return (unsigned)id;
}

/* Acknowledge (clear PENDING) for a claimed source. */
static inline void plic_ack(unsigned core, unsigned src) {
    MMIO32(PLIC_CLAIM(core)) = (uint32_t)src;
}

/* Return raw PENDING register. */
static inline uint32_t plic_pending(void) {
    return MMIO32(PLIC_PENDING);
}

#endif /* HAL_PLIC_H */
