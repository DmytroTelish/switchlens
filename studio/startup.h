// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    BootPsc, BootListener, BootMode, BootUsbPower, BootUsbHost, BootI2c,
    BootChip, BootBattery, BootClock, BootWake, BootReady
} BootPart;

typedef struct {
    BootPart next;
    unsigned retries, failures;
} BootState;

// Start immediately. Never acquire an already-open handle a second time
// or register the power listener twice. Suspend between operations, then
// let the main loop synchronize with the power listener before continuing.
static inline uint32_t startServices(BootState *s,uint32_t (*openPart)(BootPart),
        bool (*paused)(void),void (*delay)(unsigned)) {
    while (s->next<BootReady && !paused()) {
        uint32_t rc=openPart(s->next);
        if (rc && s->next==BootListener) return rc;
        if (rc && s->next<BootClock) {
            // Battery data is optional for output power. Without it the
            // service cannot qualify a powered input. Clock/wake are log only.
            unsigned limit=s->next==BootBattery ? 4 : 80;
            if (++s->failures<limit) {
                ++s->retries;
                delay(250);
                continue;
            }
            if (s->next!=BootBattery) return rc;
        }
        s->failures=0;
        ++s->next;
    }
    return 0;
}
