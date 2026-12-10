#ifndef SYSTEM1_SCHEDULER_POLICY_H
#define SYSTEM1_SCHEDULER_POLICY_H
#include "types.h"

/* Smooth weighted round-robin. Priority 0..31 maps to weight 1..32.
 * Equal credits are resolved in circular order after the last task.
 * Blocked tasks do not accumulate credit while sleeping.
 */
static inline int scheduler_pick(uint32_t count, uint32_t after,
                                 const uint8_t* ready, const uint32_t* priority,
                                 int32_t* credit) {
    uint32_t i;
    int best = -1;
    int32_t total = 0;
    if (!count) return -1;
    for (i = 1u; i <= count; ++i) {
        uint32_t k = (after + i) % count;
        int32_t weight;
        if (!ready[k]) { credit[k] = 0; continue; }
        weight = (int32_t)priority[k] + 1;
        credit[k] += weight;
        total += weight;
        if (best < 0 || credit[k] > credit[best]) best = (int)k;
    }
    if (best >= 0) credit[best] -= total;
    return best;
}
#endif
