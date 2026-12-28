// SPDX-License-Identifier: GPL-2.0-or-later
// Temporary one-shot DisplayPort experiment. Caller polls in the foreground.
#include "link_test.h"

enum {
    Fault=3, Last=0x70, Attached=0x80, Role=0x300, Host=0x200,
    Safe=0x400, Side=0x800, Source=0x1000, Busy=0x2000, Vbus=0x8000,
    Signal=0x80, Insert=0x4000, Enabled=0x8000,
    PinC=4, PinD=8
};

// Restrict the experiment to an already powered, self-powered-partner
// connection like the one observed by Studio Probe. This is not device ID.
static bool sameHost(const Port *p) {
    if (p->allow_input_power && p->power.power==1) {
        const unsigned sink=Attached|Host|Safe|0x4000;
        return !p->rc && !(p->status & 8) && (p->status & (sink|Role|Source|Vbus|Fault))==sink && p->data==1;
    }
    const uint16_t want = Attached | Host | Safe | Source | Vbus;
    return !p->rc && (p->status & (want | Role | Fault)) == want &&
           p->power.power == 2 && p->data == 1;
}

static bool selfPowered(const Port *p) {
    if (p->allow_input_power && p->power.power==1) {
        const PowerState *s=&p->power;
        // Observe an existing fixed PD contract. Never request one.
        return s->charger==1 && !(s->pdo>>30) && (s->rdo>>28)>0 &&
               (s->rdo>>28)<=7 && s->voltage>=5000 &&
               ((s->pdo>>10)&1023)*50==s->voltage &&
               ((s->rdo>>10)&1023)>0 && ((s->rdo>>10)&1023)<=(s->pdo&1023);
    }
    return p->power.voltage == 5000 && !(p->power.pdo >> 30) &&
           ((p->power.pdo >> 10) & 1023) == 100 &&
           (p->power.rdo >> 28) == 1 && (p->power.rdo & (1u<<25)) &&
           !(p->power.rdo & 0xfffff);
}

static bool validMode(const Port *p, bool retain) {
    if (p->cradle) return false;
    if (!retain) return !p->mode;
    return p->mode==1 && p->allow_input_power && p->power.power==1 && p->power.current;
}

static const char *guard(const Port *p, bool retain) {
    if (p->rc) return "Status service unavailable";
    if (!validMode(p,retain)) return "Unexpected display mode";
    if (!(p->status & Attached)) return "Connect the display input directly";
    if (!sameHost(p)) return "Waiting for stable USB host and power source";
    if (!selfPowered(p)) return "Waiting for 5 V and zero requested current";
    if (p->status & Busy) return "USB-C controller busy";
    if (p->dp != Insert) return "Unexpected DisplayPort state";
    return NULL;
}

const char *linkGuard(const Port *p) { return guard(p,false); }
const char *linkResumeGuard(const Port *p) { return guard(p,true); }

uint8_t linkPin(const uint8_t msg[5]) {
    // BM92T automatic mode discovery returns a length-prefixed Mode VDO.
    // UFP_D sink with DP signalling. Receptacles and plugs use different bytes.
    if (msg[0] != 4 || (msg[1] & 0x3d) != 5 || ((msg[2] | msg[3]) & 0xc0)) return 0;
    const uint8_t mask = (msg[1] & 0x40) ? msg[3] : msg[2];
    return mask & PinC ? PinC : mask & PinD ? PinD : 0;
}

bool linkAttached(const LinkTest *t, const Port *p) {
    return sameHost(p) && selfPowered(p) && !p->cradle && p->power.power==t->initial_role &&
           (p->status & Side) == t->side && p->power.pdo == t->pdo && p->power.rdo == t->rdo;
}

static bool samePort(const LinkTest *t, const Port *p) {
    return validMode(p,t->retain_tv) && linkAttached(t,p);
}

bool linkCanAct(const LinkTest *t, const Port *p, LinkAction a, uint8_t pin) {
    if (!samePort(t,p) || (p->status & Busy)) return false;
    switch (a) {
        case ReadBefore: case Enter:
            return !guard(p,t->retain_tv) && (p->status & Last) == t->initial_result &&
                   t->phase == (a == ReadBefore ? Armed : Entering);
        case ReadCaps: case ConfirmCaps:
            return t->phase == Entering && !(p->status & Last);
        case SetPins: case Configure:
            return t->phase == Entering && !(p->status & Last) &&
                   pin && pin == t->pin && pin == linkPin(t->caps);
        case ExitDP: return !t->retain_tv && t->phase == Stopping && t->attempted;
        default: return false;
    }
}

static void phase(LinkTest *t, LinkPhase next, uint64_t now) {
    t->phase = next;
    t->since = now;
    t->timing = false;
}

static void stop(LinkTest *t, const char *why, uint64_t now) {
    t->result = why;
    phase(t, Stopping, now);
}

static void done(LinkTest *t, const char *why, uint64_t now) {
    t->cleanup = why;
    phase(t, Finished, now);
}

static void arm(LinkTest *t, const Port *p, uint64_t now, bool press) {
    if (t->phase == NeedUnplug) {
        if (p->rc || (p->status & (Attached | Busy | Fault)) || p->dp || p->data ||
            p->power.power || p->mode || p->cradle) {
            t->timing = false;
        } else if (!t->timing) {
            t->timing = true;
            t->since = now;
        } else if (now - t->since >= 750) {
            phase(t, WaitHost, now);
        }
        return;
    }
    if (guard(p,t->retain_tv) || (t->timing && !samePort(t,p))) {
        phase(t, WaitHost, now);
        return;
    }
    if (!t->timing) {
        t->timing = true;
        t->side = p->status & Side;
        t->initial_role = p->power.power;
        t->pdo = p->power.pdo;
        t->rdo = p->power.rdo;
        t->since = now;
    } else if (t->phase == WaitHost && now - t->since >= 2000) {
        t->phase = Armed; // A press made earlier cannot start an attempt.
    } else if (t->phase == Armed && press) {
        t->initial_result = p->status & Last;
        if (linkPerform(ReadBefore, t->before, 0)) {
            t->result = "Preflight capability read failed";
            done(t, "No command sent", now);
            return;
        }
        phase(t, Entering, now);
        uint32_t rc = linkPerform(Enter, NULL, 0);
        if (rc == Skipped) {
            t->result = "Preflight changed";
            done(t, "No command sent", now);
        } else {
            t->attempted = true;
            if (rc) stop(t, "Enter request failed", now);
        }
    }
}

void linkStep(LinkTest *t, const Port *p, uint64_t now, bool press, bool cancel) {
    if (t->phase == Finished) return;
    const uint64_t elapsed = now - t->since;
    const bool gap = now - t->last_tick > 500;
    t->last_tick = now;
    if (t->phase <= Armed) {
        if (cancel || gap) phase(t, NeedUnplug, now);
        else arm(t, p, now, press);
        return;
    }

    // Never send an exit to a replacement partner or a port in fault.
    if (gap || t->interrupted || !samePort(t,p)) {
        if (!t->result) t->result = gap ? "Sampling interrupted" : "Port changed";
        done(t, !gap && !p->rc && !(p->status & Attached) ? "Cable removed" :
             "Port changed. Unplug the cable", now);
        return;
    }
    if (t->phase == Stopping || t->phase == Exiting) {
        if (elapsed >= 1000) {
            done(t, "Exit unconfirmed. Unplug the cable", now);
            return;
        }
        if (p->status & Busy) return;
        if (t->phase == Stopping) {
            if (linkPerform(ExitDP, NULL, 0))
                done(t, "Exit request failed. Unplug the cable", now);
            else phase(t, Exiting, now);
        } else if (elapsed >= 100 && !(p->status & Last) && !(p->dp & (Enabled | Signal))) {
            done(t, "DP enable and ready signals are off", now);
        }
        return;
    }
    if (cancel) {
        stop(t, "Cancelled", now);
        return;
    }
    if (t->phase == Entering || t->phase == Configuring) {
        if (elapsed >= 1500) {
            stop(t, t->phase == Entering ? "Enter timed out" : "Configure timed out", now);
            return;
        }
        if (p->status & Busy) { t->busy_seen = true; return; }
        if (elapsed < 100) return;
        if (p->status & Last) {
            stop(t, t->phase == Entering ? "Enter not acknowledged" : "Configure failed", now);
            return;
        }
    }
    switch (t->phase) {
    case Entering:
        if (linkPerform(ReadCaps, t->caps, 0)) {
            stop(t, "Capabilities unavailable", now);
        } else if (!t->initial_result && !t->busy_seen &&
                   !memcmp(t->before, t->caps, 5)) {
            stop(t, "Could not confirm fresh capabilities", now);
        } else if (!(t->pin = linkPin(t->caps)) || (t->require_c && t->pin!=PinC)) {
            stop(t, "No valid sink with pins C or D", now);
        } else {
            uint8_t verify[5] = {0};
            if (linkPerform(ConfirmCaps, verify, 0) || memcmp(verify, t->caps, 5))
                stop(t, "Capabilities changed", now);
            else if (linkPerform(SetPins, NULL, t->pin))
                stop(t, "Pin selection failed", now);
            else if (linkPerform(Configure, NULL, t->pin))
                stop(t, "Configure request failed", now);
            else phase(t, Configuring, now);
        }
        break;
    case Configuring:
        phase(t, Watching, now);
        break;
    case Watching:
        if (p->status & (Last | Busy)) {
            stop(t, "Controller state changed", now);
        } else if (elapsed >= 3000) {
            stop(t, "No stable ready signal", now);
        } else if ((p->dp & (Enabled | Signal)) == (Enabled | Signal)) {
            if (!t->timing) { t->timing = true; t->high_since = now; }
            else if (now - t->high_since >= 200) {
                t->ready_seen = true;
                stop(t, "Display ready signal detected", now);
            }
        } else t->timing = false;
        break;
    default: break;
    }
}
