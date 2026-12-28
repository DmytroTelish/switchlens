// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "output.h"

static uint32_t capture_rc,stop_rc;
static bool capture_started,signal_timeout;
static uint64_t capture_tick;

static unsigned nextGamePacket(uint8_t *out,unsigned rate,unsigned ms) {
    if (rate!=48000 || ms>=TrialMs || !foreground()) return 0;
    capture_rc=capturePump(0,pcmFeed,&q);
    if (capture_rc || !foreground()) return 0;
    // Always drain the capture queue, including during both reference pulses.
    pcmPacket(&q,out);
    if (ms<SpeakerDuration || ms>=EndReference) {
        unsigned offset=ms<SpeakerDuration ? ms : ms-EndReference;
        if (packetPCM(out,rate,offset)!=288) return 0;
    } else gameLevel(out,ms);
    measurePacket(out,ms);
    return 288;
}

static bool deliver(void) {
    gain=GameGain;
    return streamPackets(TrialMs,nextGamePacket);
}

// Never reserve the speaker endpoint if the OS exposes no samples.
static bool trySound(void) {
    capture_started=signal_timeout=false;
    capture_tick=0;
    memset(levels,0,sizeof levels);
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
    reportLevels();
    return ok && !stop_rc;
}
