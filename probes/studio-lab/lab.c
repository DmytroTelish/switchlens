// SPDX-License-Identifier: GPL-2.0-or-later
#include "lab.h"

static bool partner(const Sample *s,uint64_t now) {
    const Status *o=&s->owner;
    const UsbMatch *u=&s->in.usb;
    const Port *p=&s->in.port;
    const PowerState *w=&p->power;
    return s->in.enabled && !s->in.policy_rc && !p->rc && !p->cradle &&
        o->magic==STUDIO_MAGIC && !o->init_rc && !o->power_rc && !o->usb_rc && !o->policy_rc &&
        now-o->tick<=7500 && o->stage==WaitReplug && o->match && o->role==1 && o->data==1 &&
        !((o->status^p->status)&0x800) && !strcmp(o->message,"Replug after wake") &&
        !u->rc && u->devices==1 && u->vendor==AppleVendor && u->product==StudioProduct &&
        w->power==1 && w->charger==1 && w->current &&
        !(p->status&8) && p->allow_input_power;
}

bool mayWrite(const Lab *l,const Sample *s,uint64_t now) {
    const Port *p=&s->in.port;
    return !l->link.interrupted && actionFresh(l->last,now) && !s->in.policy && !p->mode &&
        partner(s,now) && s->in.usb.id==l->id && !memcmp(&p->power,&l->power,sizeof(l->power)) &&
        linkAttached(&l->link,p);
}

static void end(Lab *l,const char *why) {
    l->state=LabDone;
    l->reason=why;
    l->owned=false;
}

void stepLab(Lab *l,const Sample *s,uint64_t now,bool press,bool cancel) {
    const Port *p=&s->in.port;
    const bool gap=!actionFresh(l->last,now);
    l->last=now;
    if (l->state==LabDone) return;
    const bool same=partner(s,now) && l->id==s->in.usb.id &&
        !memcmp(&p->power,&l->power,sizeof(l->power)) && linkAttached(&l->link,p);
    if (l->state==LabObserve) {
        if (cancel || gap || !same || s->in.policy || linkGuard(p)) {
            l->link=(LinkTest){.phase=WaitHost,.require_c=true,.last_tick=now};
            l->power=p->power;
            l->id=s->in.usb.id;
            l->auto_rc=l->tv_rc=Skipped;
            if (cancel || gap || !partner(s,now) || s->in.policy || linkGuard(p)) return;
            press=false;
        }
        linkStep(&l->link,p,now,press,false);
        if (l->link.phase==Finished) end(l,l->link.result);
        else if (l->link.attempted) l->state=LabLink;
        return;
    }
    if (!same || gap) l->link.interrupted=true;
    if (l->state==LabLink || l->state==LabExit) {
        if (!mayWrite(l,s,now)) { end(l,"Port changed. Unplug."); return; }
        linkStep(&l->link,p,now,false,cancel);
        if (l->link.phase==Finished) end(l,l->link.cleanup);
        else if (l->state==LabLink && !cancel && l->link.phase==Stopping &&
                 l->link.ready_seen && l->link.pin==4) {
            l->started=now;
            l->tv_rc=setLabPolicy(2);
            l->owned=l->tv_rc!=Skipped;
            if (!l->owned) { end(l,"Preflight changed. Unplug."); return; }
            l->state=l->tv_rc ? LabReturn : LabSwitch;
            l->since=now;
        }
        return;
    }
    if (!s->in.policy_rc && (p->cradle || s->in.policy!=2)) {
        if (p->cradle || s->in.policy || !l->restores) { end(l,"Video owner changed. Unplug."); return; }
        l->owned=false;
    }
    if (l->state==LabSwitch || l->state==LabView) {
        bool ready=same && (p->dp&0x8080)==0x8080 && !(p->status&0x2070);
        if (l->state==LabSwitch && p->mode==1 && now-l->started<10000) {
            l->state=LabView;
            l->view=now;
        }
        if (!cancel && ready && now-l->started<40000 &&
            (l->state==LabSwitch ? now-l->started<10000 : p->mode==1 && now-l->view<30000))
            return;
        l->state=LabReturn;
        l->since=now;
    }
    if (now-l->since>=10000) {
        end(l,"Auto unconfirmed. Unplug and reboot.");
        return;
    }
    if (s->in.policy_rc) return;
    if (l->owned) {
        if (now>=l->retry) {
            l->auto_rc=setLabPolicy(0);
            ++l->restores;
            l->retry=now+(l->restores<4?300:1500);
        }
        return;
    }
    if (p->mode && now-l->since<5000) return;
    if (!mayWrite(l,s,now)) { end(l,"Auto verified. Unplug now."); return; }
    l->state=LabExit;
    l->link.last_tick=l->link.since=now;
    l->link.phase=Stopping;
}
