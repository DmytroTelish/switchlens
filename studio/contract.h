// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../probes/studio-link/link_test.h"

typedef struct {
    uint32_t count,mv,ma,role,type,input;
    bool enough;
} Supply;
static inline bool readOffers(const Port *p) {
    // The cached input offer list remains readable while DP is busy.
    // linkCanAct still refuses all commands until Busy clears.
    return !p->rc && p->power.power==1 && p->power.charger==1 && (p->status&0x148b)==0x0480;
}
static inline bool qualifyInput(Port *p,const Supply *ps,const uint32_t offers[7]) {
    // Normalize a local observation only. No requests or power settings.
    PowerState *w=&p->power;
    p->allow_input_power=false;
    unsigned pos=w->rdo>>28;
    unsigned mv=((w->pdo>>10)&1023)*50, ma=(w->pdo&1023)*10;
    unsigned op=((w->rdo>>10)&1023)*10, max=(w->rdo&1023)*10;
    if (p->rc || w->power!=1 || w->charger!=1 || p->data!=1 ||
        ps->role!=1 || ps->type!=1 || !ps->enough || !ps->input || ps->input>ma ||
        !pos || pos>ps->count || ps->count>7 || offers[pos-1]!=w->pdo ||
        (w->pdo>>30) || (w->rdo&0x0c000000) || !op || op>max || max>ma ||
        mv!=ps->mv || ma!=ps->ma || mv<5000 || mv>15000 || ma>3000) return false;
    // This display reports the default 5 V pair alongside a selected
    // third 15 V PDO. Permit only the corroborated combination seen on HOS.
    bool observed=w->voltage==5000 && w->current==500 && w->pdo==0x0004b12c &&
        w->rdo==0x3004b12c;
    if (!observed && (w->voltage!=mv || w->current!=ma)) return false;
    w->voltage=mv;
    w->current=ma;
    p->allow_input_power=true;
    return true;
}
