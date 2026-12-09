#ifndef HAL_SPINLOCK_H
#define HAL_SPINLOCK_H

#include "../common/memory_map.h"

/* Acquire lock N — spins until free. Returns when lock is held. */
static inline void spinlock_acquire(unsigned n) {
    while (MMIO32(SPINLOCK_ADDR(n)) != 0u)
        ;
}

/* Release lock N. */
static inline void spinlock_release(unsigned n) {
    MMIO32(SPINLOCK_ADDR(n)) = 0u;
}

#endif /* HAL_SPINLOCK_H */
