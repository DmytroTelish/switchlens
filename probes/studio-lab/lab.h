// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../studio/shared.h"

typedef struct {
    uint32_t count,mv,ma,role,type,input;
    bool enough;
} Supply;
static inline bool readOffers(const Port *p) {
    // The cached input offer list remains readable while DP is busy.
    // linkCanAct still refuses all commands until Busy clears.
    return !p->rc && p->power.power==1 && p->power.charger==1 && (p->status&0x1483)==0x0480;
}
bool qualifyInput(Port *p,const Supply *ps,const uint32_t offers[7]);

typedef struct { Input in; Status owner; } Sample;
typedef enum { LabObserve, LabLink, LabSwitch, LabView, LabReturn, LabExit, LabDone } LabState;
typedef struct {
    LinkTest link;
    LabState state;
    uint32_t id, tv_rc, auto_rc, restores;
    PowerState power;
    uint64_t last, started, view, retry, since, heartbeat;
    bool live;
    bool owned;
    const char *reason;
} Lab;

static inline bool commandAllowed(LinkAction a,bool focus,bool stop,bool quit) {
    return focus && (a==ExitDP || (!stop && !quit));
}
bool mayWrite(const Lab *l,const Sample *s,uint64_t now);
uint32_t setLabPolicy(unsigned value);
void monitorSample(Lab *l,const Input *in,uint64_t now,bool focused);
void stepLab(Lab *l,const Sample *s,uint64_t now,bool press,bool cancel);
