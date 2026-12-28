// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>

// Retain the current event until both calls succeed. Acknowledgement
// retries must use that exact request, even with auto-clearing events.
static inline uint32_t servicePowerRequest(uint32_t (*get)(unsigned *),
        uint32_t (*ack)(unsigned),void (*delay)(unsigned),unsigned *state) {
    uint32_t rc;
    for (unsigned i=0;(rc=get(state));++i) {
        if (i>=4) return rc;
        delay(5);
    }
    for (unsigned i=0;(rc=ack(*state));++i) {
        if (i>=4) return rc;
        delay(5);
    }
    return 0;
}

// Keep a previously latched wake through another transition. Always
// consume the notification, even if a wake is already pending.
static inline void collectWake(bool *pending,atomic_bool *requested) {
    bool received=atomic_exchange(requested,false);
    *pending=*pending || received;
}
