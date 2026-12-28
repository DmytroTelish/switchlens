// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Sample the actual port before each link operation. Even after a successful
// engine tick, the USB device, power contract or policy owner can change.
static bool fresh(Port *p) {
    if (suspended() || !actionFresh(engine.last,nowMs())) return false;
    Input check={.enabled=in.enabled,.usb=identify()};
    if (suspended() || !displayMatch(&check) || check.usb.id!=engine.usb_id) return false;
    check.port.rc=portState(&check.port);
    if (suspended() || check.port.rc) return false;
    check.policy_rc=mode(&check.port,&check.policy);
    uint64_t ms=nowMs();
    if (suspended() || check.policy_rc || check.port.cradle || !actionFresh(engine.last,ms))
        return false;
    *p=check.port;
    if (engine.link.retain_tv) return resumeValid(&engine,&check,ms);
    return !check.policy && !p->mode;
}
