// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

static uint32_t capture_rc,stop_rc;
static bool capture_started,signal_timeout;
static uint64_t capture_tick;

static unsigned nextGamePacket(uint8_t *out,unsigned rate,unsigned ms) {
    (void)ms;
    if (rate!=48000 || !foreground()) return 0;
    capture_rc=capturePump(0,pcmFeed,&q);
    if (capture_rc || !foreground()) return 0;
    pcmPacket(&q,out);
    return 288;
}

static bool deliver(void) {
    return streamPackets(30000,nextGamePacket);
}

// Never reserve the speaker endpoint if the OS exposes no samples.
static bool trySound(void) {
    capture_started=signal_timeout=false;
    capture_tick=0;
    if (!live() || !foreground()) return false;
    if (!waitForApplication() || !live() || !foreground()) return false;
    capture_rc=captureStart();
    if (capture_rc) return false;
    bool ok=false;
    capture_started=true;
    capture_tick=labNow();
    while (foreground()) {
        if (labNow()-capture_tick>=45000) { signal_timeout=true;break; }
        capture_rc=capturePump(10000000,pcmFeed,&q);
        if (capture_rc || !foreground()) break;
        if (labNow()-capture_tick>=45000) { signal_timeout=true;break; }
        if (!q.peak) {
            q.available=0;
            q.head=0;
        } else if (q.available>=PcmPrime) {
            if (live() && foreground()) ok=speakerTrial(true,action);
            break;
        }
    }
    stop_rc=captureStop();
    return ok && !stop_rc;
}
