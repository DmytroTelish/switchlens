// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Sample the actual port before each link operation. Even after a successful
// engine tick, the USB device, power contract or policy owner can change.
static bool readFresh(Input *check) {
    if (suspended() || !actionFresh(engine.last,nowMs())) return false;
    *check=(Input){.enabled=in.enabled,.usb=identify()};
    if (suspended() || !displayMatch(check) || check->usb.id!=engine.usb_id) return false;
    check->port.rc=portState(&check->port);
    if (suspended() || check->port.rc) return false;
    check->policy_rc=mode(&check->port,&check->policy);
    return !suspended() && !check->policy_rc && !check->port.cradle &&
        actionFresh(engine.last,nowMs());
}
static bool freshRefresh(uint8_t policy) {
    Input check;
    return readFresh(&check) && refreshValid(&engine,&check,nowMs(),policy);
}
static bool fresh(Port *p) {
    Input check;
    if (!readFresh(&check)) return false;
    *p=check.port;
    if (engine.link.retain_tv) return resumeValid(&engine,&check,nowMs());
    if (check.policy || p->mode) return false;
    if (engine.link.attempted)
        return engine.link.initial_result!=0x20 || !(p->status&0x78);
    // linkCanAct also checks the exact initial result on ReadBefore and Enter.
    return initialStatus(&engine,p);
}
static bool freshTV(void) {
    Port p={0};
    return in.enabled && fresh(&p) && linkAttached(&engine.link,&p) &&
        engine.link.ready_seen && engine.link.pin==4 &&
        knownSignal(&p) && !(p.status&0x2070);
}
