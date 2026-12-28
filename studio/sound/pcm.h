// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// One owner. All positions and counts refer to stereo frames except silence,
// which counts packets without input. Zero-initialize before the first use.
enum { PcmCapacity=4096, PcmPrime=1536, PcmFade=96, PcmPerMs=48 };
typedef struct {
    int16_t stereo[PcmCapacity][2];
    uint32_t frames, peak, dropped, silence, available;
    unsigned head, ramp, waiting;
    bool playing;
} PcmQueue;

static inline void pcmWipe(PcmQueue *q) {
    volatile uint8_t *p=(volatile uint8_t *)q;
    for (size_t i=0;i<sizeof *q;i++) p[i]=0;
}

static inline void pcmFeed(const int16_t *stereo,size_t frames,void *ctx) {
    PcmQueue *q=ctx;
    while (frames--) {
        if (q->available==PcmCapacity) {
            q->head=(q->head+1)%PcmCapacity;
            q->available--;
            q->dropped++;
            q->ramp=0;
        }
        unsigned tail=(q->head+q->available)%PcmCapacity;
        for (unsigned ch=0;ch<2;ch++) {
            int32_t v=*stereo++;
            uint32_t magnitude=(uint32_t)(v<0 ? -v : v);
            if (magnitude>q->peak) q->peak=magnitude;
            q->stereo[tail][ch]=(int16_t)v;
        }
        q->available++;
        q->frames++;
    }
}

// 32 ms of startup reserve accommodates 1024-frame releases. Never play
// a stale fragment after a long pause, or join it to a new session.
static inline bool pcmPacket(PcmQueue *q,uint8_t out[288]) {
    if (q->available<(q->playing ? PcmPerMs : PcmPrime)) {
        memset(out,0,288);
        q->silence++;
        if (q->available && (q->playing || ++q->waiting>=32)) {
            q->dropped+=q->available;
            q->available=q->head=0;
            memset(q->stereo,0,sizeof q->stereo);
        }
        if (!q->available) q->waiting=0;
        q->playing=false;
        q->ramp=0;
        return false;
    }
    q->waiting=0;
    q->playing=true;
    for (unsigned frame=0;frame<PcmPerMs;frame++) {
        for (unsigned ch=0;ch<2;ch++) {
            // PCM16 to signed PCM24 at 1/32 gain is a factor of 256/32.
            // Fade each stereo pair together for 2 ms. Shift unsigned only.
            int32_t v=q->stereo[q->head][ch];
            uint32_t bits=(uint32_t)(v*8*(int32_t)q->ramp/PcmFade);
            *out++=(uint8_t)bits;
            *out++=(uint8_t)(bits>>8);
            *out++=(uint8_t)(bits>>16);
            q->stereo[q->head][ch]=0;
        }
        if (q->ramp<PcmFade) q->ramp++;
        q->head=(q->head+1)%PcmCapacity;
        q->available--;
    }
    return true;
}
