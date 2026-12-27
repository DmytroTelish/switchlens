// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../studio/shared.h"

typedef struct { Input in; Status owner; } Sample;
typedef enum { LabObserve, LabLink, LabSwitch, LabView, LabReturn, LabExit, LabDone } LabState;
typedef struct {
    LinkTest link;
    LabState state;
    uint32_t id, tv_rc, auto_rc, restores;
    PowerState power;
    uint64_t last, started, view, retry, since;
    bool owned;
    const char *reason;
} Lab;

bool mayWrite(const Lab *l,const Sample *s,uint64_t now);
uint32_t setLabPolicy(unsigned value);
void stepLab(Lab *l,const Sample *s,uint64_t now,bool press,bool cancel);
