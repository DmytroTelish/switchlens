// SPDX-License-Identifier: GPL-2.0-or-later
#include "lab.h"

bool qualifyInput(Port *p,const Supply *ps,const uint32_t offers[7]) {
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
        w->power==1 && w->charger==1 && w->current && w->current<=(w->pdo&1023)*10 &&
        (w->rdo&1023)>0 && (w->rdo&1023)<=(w->pdo&1023) &&
        !(p->status&8) && p->allow_input_power;
}

bool mayWrite(const Lab *l,const Sample *s,uint64_t now) {
    const Port *p=&s->in.port;
    return l->live && s->owner.tick>=l->heartbeat && !l->link.interrupted && actionFresh(l->last,now) && !s->in.policy && !p->mode &&
        partner(s,now) && s->in.usb.id==l->id && !memcmp(&p->power,&l->power,sizeof(l->power)) &&
        linkAttached(&l->link,p);
}

// Keep continuity evidence while the OMM call blocks during the display change.
void monitorSample(Lab *l,const Input *in,uint64_t now,bool focused) {
    if (!actionFresh(l->last,now) || !focused || in->usb.rc || in->usb.devices!=1 ||
        in->usb.id!=l->id || in->usb.vendor!=AppleVendor || in->usb.product!=StudioProduct ||
        !linkAttached(&l->link,&in->port) || memcmp(&l->power,&in->port.power,sizeof(l->power)) ||
        (in->port.status&0x2078) || (in->port.dp&0x8080)!=0x8080)
        l->link.interrupted=true;
    l->last=now;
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
        if (s->owner.tick<l->heartbeat || !s->owner.tick) cancel=true;
        if (cancel || gap || !same || s->in.policy || linkGuard(p)) {
            l->link=(LinkTest){.phase=WaitHost,.require_c=true,.last_tick=now};
            l->live=false;
            l->heartbeat=s->owner.tick;
            l->power=p->power;
            l->id=s->in.usb.id;
            l->auto_rc=l->tv_rc=Skipped;
            if (cancel || gap || !partner(s,now) || s->in.policy || linkGuard(p)) return;
            press=false;
        }
        if (s->owner.tick>l->heartbeat) {
            l->live=true;
            l->heartbeat=s->owner.tick;
        }
        if (!l->live && l->link.timing) { l->link.last_tick=now;return; }
        linkStep(&l->link,p,now,press,false);
        if (l->link.phase==Finished) end(l,l->link.result);
        else if (l->link.attempted) l->state=LabLink;
        return;
    }
    if (!same || gap || s->owner.tick<l->heartbeat) l->link.interrupted=true;
    if (s->owner.tick>l->heartbeat) l->heartbeat=s->owner.tick;
    if (l->state==LabLink || l->state==LabExit) {
        if (!mayWrite(l,s,now)) { end(l,"Port changed. Unplug."); return; }
        linkStep(&l->link,p,now,false,cancel);
        if (l->link.phase==Finished) end(l,l->link.cleanup);
        else if (l->state==LabLink && !cancel && l->link.phase==Stopping &&
                 l->link.ready_seen && l->link.pin==4) {
            l->started=now;
            l->tv_rc=setLabPolicy(2);
            l->owned=l->tv_rc!=Skipped;
            if (!l->owned) { l->state=LabExit;return; }
            l->state=l->tv_rc ? LabReturn : LabSwitch;
            l->since=now;
        }
        return;
    }
    if (s->in.policy_rc && s->in.policy!=255 && s->in.policy!=2) {
        l->link.interrupted=true;
        end(l,"Policy changed. Unplug.");
        return;
    }
    if (!s->in.policy_rc && (p->cradle || s->in.policy!=2)) {
        if (p->cradle || s->in.policy || !l->restores || l->auto_rc) { end(l,"Video owner changed. Unplug."); return; }
        l->owned=false;
    }
    if (l->state==LabSwitch || l->state==LabView) {
        bool ready=!l->link.interrupted && same && (p->dp&0x8080)==0x8080 && !(p->status&0x2070);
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
