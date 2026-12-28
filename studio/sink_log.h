// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// At boot the port controller can report UFP/sink while usb:pm returns
// unknown roles. Sample the independent battery service at its existing
// cadence. These observations never qualify the peer or change a role.
static void recordSink(uint32_t battery_rc,const Supply *ps) {
    static unsigned samples;
    const Port *p=&in.port;
    unsigned s=p->status&~0x800u;
    if (samples>=6 || !in.enabled || in.sleeping || suspended() ||
        (engine.stage!=WatchingPort && engine.stage!=WaitReplug) ||
        in.policy_rc || in.policy || p->rc || p->cradle || p->mode ||
        p->dp!=0x4000 || (s!=0x4580 && s!=0x45a0) ||
        (p->data!=0 && p->data!=2) || p->power.power>1) return;
    ++samples;
    recordWakeEvent("sink_psm",battery_rc,ps->role,ps->type,ps->mv,ps->input);
    // Same read-only cached source list as Studio Probe. Read only on
    // corroborated PD input. Never send Get_Source_Cap or a role request.
    uint8_t raw[29]={0};
    uint32_t rc=Skipped,first=0,count=0;
    if (!battery_rc && ps->role==1 && ps->type==1 && !suspended()) {
        rc=readReg(8,raw,sizeof(raw));
        if (!rc && !valid_caps(raw)) rc=Skipped;
        if (!rc) {
            first=le32(raw+1);
            count=raw[0]/4;
        }
    }
    recordWakeEvent("sink_offer",rc,count,first,(first>>25)&1,0);
}
