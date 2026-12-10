#include "scheduler_policy.h"

int main(void) {
    uint8_t ready[3] = {1,1,1};
    uint32_t priority[3] = {0,3,7};
    int32_t credit[3] = {0,0,0};
    unsigned hits[3] = {0,0,0};
    unsigned i, after = 2;
    int next;
    for (i = 0; i < 1300u; ++i) {
        next = scheduler_pick(3u, after, ready, priority, credit);
        if (next < 0 || next > 2) return 1;
        ++hits[next]; after = (unsigned)next;
    }
    if (hits[0] != 100u || hits[1] != 400u || hits[2] != 800u) return 2;
    ready[1] = ready[2] = 0;
    if (scheduler_pick(3u, after, ready, priority, credit) != 0 ||
        credit[1] || credit[2]) return 3;
    ready[0] = 0;
    if (scheduler_pick(3u, 0u, ready, priority, credit) != -1) return 4;
    ready[0] = ready[1] = ready[2] = 1;
    priority[0] = priority[1] = priority[2] = 15;
    after = 2u;
    for (i = 0; i < 300u; ++i) {
        next = scheduler_pick(3u, after, ready, priority, credit);
        if (next != (int)(i % 3u)) return 5;
        after = (unsigned)next;
    }
    return 0;
}
