// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// All words below are diagnostics. A cached offer or selected PDO may
// predate the connection. Neither can identify a partner or qualify power.
static uint32_t checkSnapshot(uint8_t reg,uint16_t expected) {
    uint8_t word[2]={0};
    uint32_t rc=suspended()?Skipped:readReg(reg,word,sizeof(word));
    if (rc) return rc;
    return (word[0]|word[1]<<8)==expected ? 0:Skipped;
}

static uint32_t cachedWord(uint8_t reg,uint32_t *word) {
    uint8_t raw[5]={0};
    uint32_t rc=suspended()?Skipped:readReg(reg,raw,sizeof(raw));
    if (rc) return rc;
    if (raw[0]!=4) return Skipped;
    *word=le32(raw+1);
    return 0;
}

static void recordCached(const Port *p,bool sink) {
    // Fence the chip reads with port observations. Keep errors separate
    // so a malformed or absent offer list doesn't hide the two raw words.
    uint32_t guard=checkSnapshot(3,p->status);
    uint8_t offers[29]={0};
    uint32_t offer_rc=Skipped;
    if (!guard && sink && !suspended()) {
        offer_rc=readReg(8,offers,sizeof(offers));
        if (!offer_rc && !valid_caps(offers)) offer_rc=Skipped;
    }
    uint32_t pdo=0,rdo=0;
    uint32_t rc=guard ? guard:cachedWord(0x28,&pdo);
    if (!rc) rc=cachedWord(0x2b,&rdo);
    if (!guard) guard=checkSnapshot(0x18,p->dp);
    if (!guard) guard=checkSnapshot(3,p->status);
    if (suspended()) guard=Skipped;
    if (guard) rc=offer_rc=guard;
    if (rc) pdo=rdo=0;
    if (sink) {
        unsigned count=offer_rc ? 0:offers[0]/4;
        uint32_t first=count ? le32(offers+1):0;
        recordWakeEvent("sink_offer",offer_rc,count,first,(first>>25)&1,(first>>29)&1);
        unsigned pos=rdo>>28;
        if (pos>count) pos=0;
        uint32_t selected=pos ? le32(offers+1+4*(pos-1)):0;
        recordWakeEvent("sink_words",rc,pdo,rdo,selected,pos);
    } else {
        recordWakeEvent("host_words",rc,pdo,rdo,p->power.pdo,p->power.rdo);
    }
}

static void recordSink(uint32_t battery_rc,const Supply *ps) {
    static unsigned samples;
    static bool sampled_source,sampled_input;
    const Port *p=&in.port;
    unsigned s=p->status&~0x800u;
    if (!in.enabled || in.sleeping || suspended() || in.policy_rc || p->rc || p->cradle)
        return;

    // One comparison per power direction, after the display is playing.
    // In source mode the selected PDO represents Switch output, so do
    // not interpret cached partner source capabilities in that role.
    if (engine.stage==Playing) {
        if (!engine.owned || in.policy!=2 || p->mode!=1 || p->data!=1 ||
            !displayMatch(&in) || in.usb.id!=engine.usb_id ||
            (p->dp!=0x808a && p->dp!=0x818a)) return;
        if (!sampled_source && s==0x9680 && p->power.power==2 && p->power.voltage==5000)
            sampled_source=true;
        else if (!sampled_input && s==0x4680 && p->power.power==1 && p->allow_input_power)
            sampled_input=true;
        else return;
        recordCached(p,false);
        return;
    }

    // On an attached boot usb:pm and PSM can both return unknown roles
    // even though the chip sees an attached UFP/sink. Compare directly
    // with its read-only cache at the existing battery sampling cadence.
    if (samples>=6 || (engine.stage!=WatchingPort && engine.stage!=WaitReplug) ||
        in.policy || p->mode || p->dp!=0x4000 || (s!=0x4580 && s!=0x45a0) ||
        (p->data!=0 && p->data!=2) || p->power.power>1) return;
    ++samples;
    recordWakeEvent("sink_psm",battery_rc,ps->role,ps->type,ps->mv,ps->input);
    recordCached(p,true);
}
