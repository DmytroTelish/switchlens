// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// On three boots a sample of 10 preceded another power transition by
// 1936-1949 ms. Give the OS time to finish it before touching the link.
// These are observations, not a documented mapping of buttons to reasons.
static bool settleWake(uint32_t rc,uint32_t raw) {
    recordWakeEvent("wake_raw",rc,rc?0:raw,0,0,0);
    in.normal_wake=false;
    if (suspended()) return false;
    in.normal_wake=!rc && raw==1;
    if (rc || raw!=10 || !in.enabled ||
        (!engine.sink_resume && !(engine.was_playing && engine.owned)))
        return true;

    recordWakeEvent("settle_start",0,raw,2500,0,0);
    unsigned waited=0;
    while (waited<2500 && !suspended()) {
        delay(50);
        waited+=50;
    }
    if (!suspended()) in.enabled=option(ENABLE_PATH)==1;
    if (suspended()) {
        recordWakeEvent("settle_cancel",0,raw,waited,0,0);
        return false;
    }
    recordWakeEvent("settle_end",0,raw,waited,in.enabled,0);
    return true;
}
