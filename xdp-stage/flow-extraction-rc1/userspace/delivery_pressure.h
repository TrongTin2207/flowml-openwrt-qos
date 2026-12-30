#ifndef DELIVERY_PRESSURE_H
#define DELIVERY_PRESSURE_H
#include <stdint.h>
static inline unsigned delivery_pressure_percent(uint64_t used, uint64_t capacity) {
    if (!capacity) return 100U;
    if (used >= capacity) return 100U;
    return (unsigned)((100ULL * used) / capacity);
}
static inline int delivery_pressure_warning(uint64_t used,uint64_t capacity,unsigned threshold) {
    if(!capacity) return 1;
    return used * 100ULL >= capacity * (uint64_t)threshold;
}
#endif
