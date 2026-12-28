// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine.h"

bool displayMatch(const Input *in) {
    const UsbMatch *u=&in->usb;
    return !u->rc && u->devices==1 && u->vendor==AppleVendor && u->product==StudioProduct;
}

static bool same(const Engine *e,const Input *in) {
    return displayMatch(in) && in->usb.id==e->usb_id && linkAttached(&e->link,&in->port);
}

static void stage(Engine *e,Stage next,uint64_t ms,const char *why) {
    e->stage=next;
    e->since=ms;
    e->lost=0;
    e->reason=why;
}

static void measure(Trend *t,const Input *in,uint64_t ms) {
    if (!in->power_valid || !in->charging || in->port.power.power!=1 ||
        in->battery>100000) {
        *t=(Trend){0};
        return;
    }
    if (!t->tracking) *t=(Trend){.tracking=true,.first=in->battery,.since=ms};
    t->net_gain=ms-t->since>=300000 && in->battery>=t->first+100;
}

// A later TV read cannot re-establish ownership after another program took it.
void observePolicy(Engine *e,uint8_t policy,bool cradle) {
    if (!e->owned || (!cradle && policy==2)) return;
    e->owned=false;
    if (cradle || policy || !e->restores || e->restore_rc) {
        e->link.interrupted=true;
        e->requested_audio=0;
    }
}

static void audio(Engine *e,const Input *in,bool release,uint64_t ms) {
    if (in->audio_rc || !in->audio) return;
    if (e->requested_audio) {
        // Respect subsequent user/system selection, including a headset.
        if (in->audio!=e->requested_audio) e->requested_audio=0;
        else if (release && ms>=e->audio_retry) {
            e->audio_set_rc=studioRoute(e->previous_audio);
            e->audio_retry=ms+250; // Read the effective route on a later poll.
        }
        return;
    }
    if (release || e->tried_audio) return;
    e->tried_audio=true;
    if (in->audio!=TVRoute || in->preference==LeaveSystem) return;
    const uint8_t want=in->preference==PreferInternal ? InternalRoute : USBRoute;
    if (want==USBRoute && !in->usb.audio) return;
    e->previous_audio=in->audio;
    e->audio_set_rc=studioRoute(want);
    if (!e->audio_set_rc) e->requested_audio=want;
}

static void release(Engine *e,const Input *in,uint64_t ms,const char *why) {
    e->refresh=NoRefresh;
    if (e->stage==Playing) e->played=ms-e->started;
    if (e->link.retain_tv) {
        e->link.retain_tv=false;
        e->link.interrupted=true; // Never send exit to a partner after a failed resume.
    }
    if (!same(e,in)) e->link.interrupted=true;
    e->audio_retry=e->retry=0;
    stage(e,Restoring,ms,why);
}

static void restore(Engine *e,const Input *in,uint64_t ms) {
    if (!same(e,in)) e->link.interrupted=true;
    if (in->policy_rc) return; // OMM remains usable if USB status fails.
    if (in->port.cradle || (in->policy!=2 && in->policy!=0)) {
        e->owned=false;
        e->requested_audio=0;
        stage(e,WaitReplug,ms,"External mode owner");
        return;
    }
    if (ms-e->since<3000) audio(e,in,true,ms);
    else if (e->requested_audio) {
        e->requested_audio=0;
        e->reason="Audio restore unconfirmed";
    }
    if (e->owned && in->policy==2) {
        if (ms>=e->retry) {
            e->restore_rc=studioPolicy(0);
            ++e->restores;
            e->retry=ms+(e->restores<3?300:3000);
        }
        return; // Require a fresh readback.
    }
    e->owned=false;
    if (e->requested_audio || (in->port.mode && ms-e->since<5000)) return;
    if (in->policy) e->link.interrupted=true;
    if (!e->link.interrupted && !in->port.mode && e->link.attempted) {
        e->link.phase=Stopping;
        e->link.last_tick=e->link.since=ms;
        stage(e,ClearingDP,ms,e->reason);
    } else stage(e,WaitReplug,ms,e->reason);
}

// Normal discovery still requires handheld. This path keeps a TV selection
// we already own only while the powered display is freshly verified.
static bool poweredTV(const Engine *e,const Input *in) {
    const Port *p=&in->port;
    return e->owned && in->enabled && !in->sleeping && !in->policy_rc &&
        in->policy==2 && p->mode==1 && !p->cradle && displayMatch(in) &&
        !p->rc && p->allow_input_power && p->power.power==1 && p->power.current &&
        (p->status&0x800)==e->wake_side;
}

bool resumeValid(const Engine *e,const Input *in,uint64_t ms) {
    return e->stage==Handshaking && e->refresh==NoRefresh && e->link.retain_tv && !e->link.interrupted &&
        ms-e->since<10000 && actionFresh(e->link.last_tick,ms) &&
        // Require a clean result before ordinary insert-only wake commands.
        (e->link.attempted || !(in->port.status&0x70)) &&
        poweredTV(e,in) && same(e,in);
}

bool knownSignal(const Port *p) {
    return p->dp==0x808a || p->dp==0x818a;
}

// A lone Awake can arrive during initial discovery. Discard any elapsed
// stability time without clearing an existing unplug requirement.
bool discoveryAwake(Engine *e,bool woke,uint64_t ms) {
    if (woke || e->sleeping || e->stage!=WatchingPort || e->wake_until ||
        e->link.attempted || e->owned) return false;
    LinkPhase phase=e->link.phase==NeedUnplug ? NeedUnplug : WaitHost;
    e->link=(LinkTest){.phase=phase,.last_tick=ms};
    e->usb_seen=false;
    e->replug=NoBaseline;
    e->empty_before_sleep=false;
    return true;
}

// 0.2.6 saw LASTCMD=aborted on an empty port (0020) and again after
// attachment (9EA0). Only carry this exact result over a measured unplug.
// A change before Enter revokes the exception for this connection.
static Replug observeReplug(Engine *e,const Input *in,uint64_t ms) {
    const Port *p=&in->port;
    if (e->stage!=WatchingPort || e->owned || e->sleeping || e->wake_until ||
        e->link.attempted || !in->enabled || in->sleeping || in->policy_rc ||
        in->policy || p->mode || p->cradle || p->rc || in->usb.rc) return NoBaseline;
    Replug prior=actionFresh(e->last,ms) ? e->replug : NoBaseline;
    if (p->status==0x0020 && !p->dp && !p->power.power && !p->data && !in->usb.devices) {
        if (prior!=TimingEmpty && prior!=ProvenEmpty) e->empty_since=ms;
        return ms-e->empty_since>=750 ? ProvenEmpty : TimingEmpty;
    }
    if (prior<ProvenEmpty || p->dp!=0x4000) return NoBaseline;
    if (prior==ProvenEmpty) e->source_side=p->status&0x800;
    if ((p->status&0x800)!=e->source_side) return NoBaseline;
    // Allow the observed source startup while the OS still reports no roles.
    unsigned s=p->status&~0x800u;
    if (prior!=SourceMatched && (s==0x12a0 || s==0x96a0) &&
        !p->power.power && !p->data && !in->usb.devices) return SourceStarting;
    if (s!=0x96a0 || linkGuard(p)) return NoBaseline;
    if (!in->usb.devices && prior!=SourceMatched) return SourceStarting;
    if (!displayMatch(in) || (prior==SourceMatched &&
        (in->usb.id!=e->usb_id || !linkAttached(&e->link,p)))) return NoBaseline;
    return SourceMatched;
}

bool initialStatus(const Engine *e,const Port *p) {
    if (!(p->status&0x78)) return true;
    return e->replug==SourceMatched && e->stage==WatchingPort &&
        !e->wake_until && !e->link.retain_tv && !e->link.attempted &&
        p->status==(0x96a0|e->source_side) && !linkGuard(p);
}

static bool invalidReady(const LinkTest *t,const Port *p) {
    return t->phase==Watching && (p->dp&0x8080)==0x8080 && !knownSignal(p);
}

// On 0.2.4 HPD stayed asserted after sleep while both screens were dark.
// This identifies a refresh candidate. It cannot confirm a visible image.
static bool retainedSignal(const Engine *e,const Input *in) {
    const Port *p=&in->port;
    return e->link.require_c && e->link.pin==4 &&
        e->link.ready_seen && linkAttached(&e->link,p) && !(p->status&0x2070) &&
        knownSignal(p);
}

// An active, already powered link rejected rediscovery after Stop on
// 0.2.7. Leave DP alone and refresh only our own video policy, once.
static bool refreshLink(const Engine *e,const Input *in) {
    return in->enabled && !in->sleeping && !in->policy_rc && !in->port.cradle &&
        displayMatch(in) && in->usb.id==e->usb_id && in->port.allow_input_power &&
        in->port.power.power==1 && in->port.power.current &&
        (in->port.status&0x800)==e->wake_side && retainedSignal(e,in);
}

// Also used on a separate platform sample immediately before each write.
bool refreshValid(const Engine *e,const Input *in,uint64_t ms,uint8_t policy) {
    const LinkTest *t=&e->link;
    if (e->stage!=Handshaking || e->sleeping || !t->retain_tv || !t->interrupted ||
        t->attempted || t->phase!=Finished || ms-e->since>=10000 ||
        !actionFresh(t->last_tick,ms) || !refreshLink(e,in)) return false;
    if (policy==0)
        return e->refresh==CheckSignal && ms-e->since>=250 && poweredTV(e,in);
    return policy==2 && e->refresh==ConfirmHandheld && !e->owned &&
        !in->policy && !in->port.mode && ms-t->since>=250;
}

static void refreshTV(Engine *e,const Input *in,uint64_t ms) {
    LinkTest *t=&e->link;
    // A synchronous Auto call took 565 ms on hardware. No write is
    // authorized from its return alone. Start a fresh stability window
    // only after observing Auto and handheld together.
    if (!refreshLink(e,in) || ms-e->since>=10000 ||
        (e->refresh!=WaitHandheld && !actionFresh(t->last_tick,ms))) {
        release(e,in,ms,"Video refresh interrupted");
        return;
    }
    t->last_tick=ms;
    if (e->refresh==CheckSignal) {
        if (!poweredTV(e,in)) {
            release(e,in,ms,"TV ownership changed");
            return;
        }
        if (ms-e->since<250) return;
        if (!refreshValid(e,in,ms,0)) {
            release(e,in,ms,"Auto check failed");
            return;
        }
        e->restore_rc=studioPolicy(0);
        ++e->restores;
        if (e->restore_rc) {
            release(e,in,ms,"Auto request failed");
            return;
        }
        // After accepted Auto, a later TV owner is no longer ours.
        e->owned=false;
        e->refresh=WaitHandheld;
        t->since=ms;
        e->reason="Waiting for handheld mode";
        return;
    }
    if (in->policy || e->owned || in->port.mode>1) {
        release(e,in,ms,"External mode owner");
        return;
    }
    if (e->refresh==WaitHandheld) {
        if (ms-t->since>=5000) {
            release(e,in,ms,"Handheld mode timeout");
            return;
        }
        if (in->port.mode) return;
        e->refresh=ConfirmHandheld;
        t->since=ms;
        e->reason="Checking powered display in handheld";
        return;
    }
    if (in->port.mode || e->refresh!=ConfirmHandheld) {
        release(e,in,ms,"Handheld mode changed");
        return;
    }
    if (ms-t->since<250) return;
    if (!refreshValid(e,in,ms,2)) {
        release(e,in,ms,"TV refresh check failed");
        return;
    }
    e->tv_rc=studioPolicy(2);
    e->owned=e->tv_rc!=Skipped;
    e->restores=0;
    if (e->tv_rc) {
        release(e,in,ms,"TV refresh failed");
        return;
    }
    t->retain_tv=false;
    e->refresh=ConfirmTV;
    stage(e,SwitchingTV,ms,"Waiting for refreshed TV mode");
}

static void resumeTV(Engine *e,const Input *in,uint64_t ms) {
    LinkTest *t=&e->link;
    const Port *p=&in->port;
    if (e->refresh!=NoRefresh) {
        refreshTV(e,in,ms);
        return;
    }
    if (!resumeValid(e,in,ms) || (t->phase<=Armed && linkResumeGuard(p)) ||
        invalidReady(t,p)) {
        release(e,in,ms,"TV resume interrupted");
        return;
    }
    linkStep(t,p,ms,t->phase==Armed,false);
    if (t->phase==Finished || t->phase==Stopping) {
        if (t->interrupted || !retainedSignal(e,in)) {
            release(e,in,ms,"TV resume failed");
            return;
        }
        t->retain_tv=false;
        e->started=ms;
        e->played=0;
        stage(e,Playing,ms,"TV link restored after wake");
    }
}

// On an attached boot, the OS may leave the port in device mode with no
// USB identity. This is only permission to look again after a normal wake.
// Never act on this sample or reuse it as proof of the partner or power.
static bool waitingSink(const Engine *e,const Input *in) {
    const Port *p=&in->port;
    unsigned state=p->status&~0x800u;
    return e->stage==WatchingPort && e->link.phase==WaitHost && !e->link.attempted &&
        !e->owned && !e->wake_until && !e->usb_seen && in->enabled &&
        !in->policy_rc && !in->policy && !in->usb.devices && !in->usb.rc &&
        !p->cradle && !p->mode && !p->rc && (state==0x4580 || state==0x45a0) &&
        p->dp==0x4000 && (p->data==0 || p->data==2) && p->power.power<=1;
}

// A system-negotiated change to input power need not break a working
// video link. Never initiate a role change. Do not authorize ExitDP
// against a connection whose original power words no longer match.
static void followInput(Engine *e,const Input *in,uint64_t ms) {
    const Port *p=&in->port;
    LinkTest *t=&e->link;
    if (e->stage!=Playing || !e->owned || !in->enabled || in->sleeping || e->sleeping ||
        t->initial_role!=2 || !actionFresh(e->last,ms) || (e->lost && !e->power_since) ||
        in->policy_rc || in->policy!=2 || p->mode!=1 || p->cradle || p->rc ||
        !displayMatch(in) || in->usb.id!=e->usb_id || !knownSignal(p) ||
        p->status!=(0x4680|t->side) || !p->allow_input_power || p->data!=1 ||
        p->power.power!=1 || !p->power.current || !p->power.pdo || !p->power.rdo) {
        e->power_since=0;
        return;
    }
    if (!e->power_since || e->next_pdo!=p->power.pdo || e->next_rdo!=p->power.rdo) {
        e->power_since=ms;
        e->next_pdo=p->power.pdo;
        e->next_rdo=p->power.rdo;
    } else if (ms-e->power_since>=250 && ms-e->lost<1000) {
        LinkTest next=*t;
        next.initial_role=1;
        next.pdo=e->next_pdo;
        next.rdo=e->next_rdo;
        next.interrupted=true;
        if (linkAttached(&next,p)) *t=next;
        e->power_since=0;
    }
}

// Only retain discovery across two empty observations. Never clear a
// failed-link unplug requirement, ownership or a pending wake attempt.
static bool emptyDiscovery(const Engine *e,const Input *in) {
    const Port *p=&in->port;
    return e->stage==WatchingPort && e->link.phase==WaitHost &&
        !e->owned && !e->link.attempted && !e->wake_until && !e->usb_seen &&
        in->enabled && !in->policy_rc && !in->policy && !in->usb.rc && !in->usb.devices &&
        !p->rc && !p->cradle && !p->mode && !p->dp && !p->data && !p->power.power &&
        (p->status==0 || p->status==0x0020);
}

// 0.2.10 observed this exact source contract on wake and again on the
// successful replug. It permits discovery only, never a role change.
static bool sourceHost(const Port *p) {
    return (p->status&~0x800u)==0x9680 && !p->allow_input_power &&
        p->power.power==2 && !p->power.charger && p->power.voltage==5000 &&
        p->power.current==500 && p->power.pdo==0x22019032 &&
        p->power.rdo==0x12000000 && !linkGuard(p);
}

void step(Engine *e,const Input *in,uint64_t ms) {
    const Port *p=&in->port;
    // Only the initial observation can start discovery without first
    // seeing an empty port. A later disable, sleep or failed handshake
    // must never be mistaken for startup, even if the tick was zero.
    if (!e->observed) {
        e->observed=true;
        if (in->enabled && !in->sleeping)
            e->link=(LinkTest){.phase=WaitHost,.last_tick=ms};
    }
    Replug previous=e->replug;
    e->replug=observeReplug(e,in,ms);
    followInput(e,in,ms);
    if (in->sleeping) {
        e->source_wake=false;
        if (!in->enabled) e->empty_before_sleep=false;
        if (!e->sleeping) {
            e->was_playing=e->stage==Playing && e->owned && in->enabled && !e->lost;
            // The main loop consumes the last observation after sleep.
            // Its age includes sleep. All authorization uses new samples.
            e->sink_resume=e->waiting_sink && in->enabled;
            e->waiting_sink=false;
            if (!e->sink_resume) e->wake_side=e->link.side;
            e->wake_until=0;
        }
        e->sleeping=true;
        return; // No hardware or file operations during a power transition.
    }
    // Empty authorizes a fresh look only. It never grants permission
    // to ignore a nonzero command result on the new connection.
    if (!e->sleeping) e->empty_before_sleep=emptyDiscovery(e,in);
    e->waiting_sink=!e->sleeping && waitingSink(e,in);
    if (e->waiting_sink) e->wake_side=p->status&0x800;
    if (e->link.attempted && !actionFresh(e->last,ms)) e->link.interrupted=true;
    e->last=ms;
    if (!in->policy_rc) observePolicy(e,in->policy,p->cradle);
    if (e->stage!=Playing || !same(e,in) || !knownSignal(p) ||
        in->policy_rc || !e->owned) e->trend=(Trend){0};
    if (e->sleeping) {
        e->sleeping=false;
        e->link.interrupted=true;
        if (e->was_playing && in->woke && in->enabled) e->wake_until=ms+20000;
        e->was_playing=false;
        bool normal=in->woke && in->normal_wake && in->enabled &&
            !e->owned && !in->policy_rc && !in->policy && !p->mode && !p->cradle;
        if (normal && e->empty_before_sleep && emptyDiscovery(e,in)) {
            // Still empty after a normal wake. Reset all timing and
            // capability data, but keep watching through a quick resleep.
            e->link=(LinkTest){.phase=WaitHost,.last_tick=ms};
            e->replug=NoBaseline;
            return;
        }
        // With no old partner to resume, bind the side on this sample.
        // A source may enumerate late, but must keep the same contract.
        e->source_wake=normal && e->empty_before_sleep && sourceHost(p) &&
            !in->usb.rc && (!in->usb.devices || displayMatch(in));
        bool new_host=e->empty_before_sleep && displayMatch(in) &&
            (p->status&~0x800u)==0x4680 && p->allow_input_power &&
            p->power.power==1 && p->power.current && !linkGuard(p);
        e->empty_before_sleep=false;
        bool discover=normal && (e->sink_resume || new_host || e->source_wake);
        if (discover) {
            if (new_host || e->source_wake) e->wake_side=p->status&0x800;
            e->wake_until=ms+20000;
            stage(e,WaitReplug,ms,e->source_wake ? "Waiting for display identity" : "Waiting for powered host");
        }
        e->sink_resume=false;
        bool hold=e->wake_until && in->preference==LeaveSystem && !e->requested_audio &&
            poweredTV(e,in);
        bool ready=hold && retainedSignal(e,in);
        if (hold && (ready || !linkResumeGuard(p))) {
            e->wake_until=0;
            e->usb_id=in->usb.id;
            e->played=0;
            e->trend=(Trend){0};
            if (ready) {
                // Drop command state, including permission to send ExitDP.
                e->link=(LinkTest){.phase=Finished,.last_tick=ms,.require_c=true,.retain_tv=true,
                    .interrupted=true,.ready_seen=true,.pin=4,.side=e->wake_side,
                    .initial_role=p->power.power,.pdo=p->power.pdo,.rdo=p->power.rdo};
                e->refresh=CheckSignal;
                stage(e,Handshaking,ms,"Checking existing TV signal");
                return;
            }
            // Insert only. Obtain fresh capabilities before rebuilding the link.
            e->link=(LinkTest){.phase=WaitHost,.last_tick=ms,.require_c=true,.retain_tv=true};
            stage(e,Handshaking,ms,"Reconnecting with TV policy held");
            linkStep(&e->link,p,ms,false,false);
            return;
        }
        if (!discover)
            release(e,in,ms,e->wake_until?"Checking display power after wake":"Replug after wake");
    }
    const bool detached=!p->rc && !(p->status&0x80) && !p->dp && !p->data && !p->power.power;
    bool eligible=in->enabled && !in->policy_rc && !in->policy && displayMatch(in);
    if (e->wake_until) {
        // The old TV request must be settled before any re-entry. Do not
        // reuse pre-sleep discovery, USB device ID or capabilities.
        bool power_ok=e->source_wake ? sourceHost(p) :
            p->allow_input_power && p->power.power==1 && p->power.current;
        bool matching=eligible && !p->mode && !p->cradle && !p->rc && power_ok &&
            (p->status&0x800)==e->wake_side && !(p->status&0x78) && !linkGuard(p);
        if (ms>=e->wake_until || !in->enabled || detached ||
            (e->source_wake && (!power_ok || in->usb.rc || in->policy_rc || in->policy)) ||
            (!in->policy_rc && (p->cradle || (in->policy && !e->owned))) ||
            (!p->rc && ((p->status&3) || (p->status&0x80 && (p->status&0x800)!=e->wake_side))) ||
            (!in->usb.rc && in->usb.devices && !displayMatch(in)) ||
            (e->stage==WatchingPort && (!matching || in->usb.id!=e->usb_id ||
                !actionFresh(e->link.last_tick,ms) ||
                (e->link.timing && !linkAttached(&e->link,p))))) {
            e->wake_until=0;
            e->source_wake=false;
            if (e->stage==WatchingPort || e->stage==WaitReplug)
                stage(e,WaitReplug,ms,"Wake retry unavailable. Replug.");
        } else if (e->stage==WaitReplug && !e->owned && matching) {
            e->link=(LinkTest){.phase=WaitHost,.last_tick=ms,.require_c=true};
            e->usb_seen=true;
            e->usb_id=in->usb.id;
            stage(e,WatchingPort,ms,e->source_wake ? "Confirming display" : "Confirming powered display");
        }
    }
    switch (e->stage) {
    case WatchingPort: {
        if (!in->enabled) {
            e->link=(LinkTest){.last_tick=ms};
            e->usb_seen=false;
            return;
        }
        if (e->link.phase==NeedUnplug) {
            linkStep(&e->link,p,ms,false,false);
            return;
        }
        if (!eligible || !initialStatus(e,p) || (previous==SourceMatched && e->replug!=SourceMatched) ||
            (e->usb_seen && in->usb.id!=e->usb_id)) {
            e->usb_seen=false;
            e->link=(LinkTest){.phase=WaitHost,.last_tick=ms};
            return;
        }
        // Start a new stability interval if a slow first poll opened a
        // gap before arming. Never carry time across a missing sample.
        if (e->link.phase==WaitHost && !actionFresh(e->link.last_tick,ms))
            e->link=(LinkTest){.phase=WaitHost,.last_tick=ms};
        e->usb_id=in->usb.id;
        e->usb_seen=true;
        e->link.require_c=true;
        if (e->link.phase==Armed) {
            e->wake_until=0; // Consume before the first action.
            e->source_wake=false;
        }
        linkStep(&e->link,p,ms,e->link.phase==Armed,false);
        if (e->link.phase==Finished || e->link.attempted) e->replug=NoBaseline;
        if (e->link.phase==Finished) stage(e,WaitReplug,ms,e->link.result);
        else if (e->link.attempted) {
            e->played=e->restores=0;
            e->trend=(Trend){0};
            e->tried_audio=false;
            e->previous_audio=e->requested_audio=0;
            e->tv_rc=e->restore_rc=e->audio_set_rc=Skipped;
            stage(e,Handshaking,ms,"DisplayPort negotiation");
        }
        break;
    }
    case Handshaking:
        if (e->link.retain_tv) {
            resumeTV(e,in,ms);
            break;
        }
        if (!same(e,in)) {
            stage(e,WaitReplug,ms,"Connection changed");
            break;
        }
        linkStep(&e->link,p,ms,false,!eligible || invalidReady(&e->link,p));
        if (e->link.phase==Finished) stage(e,WaitReplug,ms,e->link.result);
        else if (e->link.initial_result==0x20 && e->link.phase==Stopping && (p->status&0x78))
            stage(e,WaitReplug,ms,"Command unconfirmed. Replug.");
        else if (e->link.ready_seen && e->link.phase==Stopping && eligible && knownSignal(p)) {
            e->tv_rc=studioPolicy(2);
            e->owned=e->tv_rc!=Skipped; // A transport error may follow a successful write.
            if (e->tv_rc) release(e,in,ms,"TV request failed");
            else stage(e,SwitchingTV,ms,"Waiting for TV mode");
        }
        break;
    case SwitchingTV:
    case Playing:
        if (e->refresh==ConfirmTV && (!refreshLink(e,in) || in->port.mode>1 ||
                                     ms-e->since>=12000)) {
            release(e,in,ms,"TV refresh unconfirmed");
            break;
        }
        if (!e->owned) {
            release(e,in,ms,"Policy changed");
            break;
        }
        if (!in->enabled || detached ||
            (!in->usb.rc && in->usb.devices && in->usb.id!=e->usb_id)) {
            release(e,in,ms,!in->enabled?"Disabled":"Connection changed");
            break;
        }
        if (!same(e,in) || !knownSignal(p) || in->policy_rc) {
            if (!e->lost) e->lost=ms;
            if (!same(e,in)) e->link.interrupted=true;
            if (ms-e->lost>=1000) release(e,in,ms,"Lost display signal");
            break;
        }
        e->lost=0;
        if (in->policy!=2 || (e->stage==Playing && !p->mode)) {
            release(e,in,ms,"Policy changed");
        } else if (e->stage==SwitchingTV) {
            if (p->mode==1) {
                e->refresh=NoRefresh;
                e->started=ms;
                stage(e,Playing,ms,"TV mode confirmed");
            } else if (ms-e->since>=12000) release(e,in,ms,"TV mode timeout");
        } else {
            e->played=ms-e->started;
            measure(&e->trend,in,ms);
            if (e->played>=1000) audio(e,in,false,ms);
        }
        break;
    case Restoring:
        restore(e,in,ms);
        break;
    case ClearingDP:
        if (!same(e,in)) stage(e,WaitReplug,ms,"Connection changed");
        else {
            linkStep(&e->link,p,ms,false,false);
            if (e->link.phase==Finished) stage(e,WaitReplug,ms,e->link.cleanup);
        }
        break;
    case WaitReplug:
        if (detached && !in->policy_rc && !in->policy && !p->mode) {
            e->link=(LinkTest){0};
            e->usb_seen=false;
            stage(e,WatchingPort,ms,"Ready for new connection");
        }
        break;
    }
}
