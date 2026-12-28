// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../shared.h"
static inline bool stopOnPower(uint32_t rc,unsigned state) {
    // Ignore a lone initial Awake notification. Cancellation is latched.
    return rc || state!=0;
}
static inline bool soundLive(const Status *s,uint64_t now,int enabled) {
    return enabled==1 && s->magic==STUDIO_MAGIC && s->tick<=now && now-s->tick<7000 &&
        !s->init_rc && !s->usb_rc && !s->power_rc && !s->policy_rc && s->stage==Playing &&
        s->match==1 && s->stream==1 && s->protocol==32 && s->mode==1 && s->policy==2 &&
        s->data==1 && (s->role==1 || s->role==2) && (s->dp==0x808a || s->dp==0x818a);
}
