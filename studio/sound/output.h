// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <math.h>
#include <stdatomic.h>
#include "settings.h"
#include "pcm.h"
#include "../../probes/studio-formats/speaker.h"

enum { TrialMs=30000, PlayMs=12*60*60*1000, EndReference=TrialMs-SpeakerDuration,
       ReferencePeak=166000, Unity=65536, GameGain=4*Unity };
// The monitor publishes a single control value. No file I/O in the USB loop.
static atomic_uint targetVolume=DefaultVolume;
static atomic_bool manualStop;
static bool playMode;
static unsigned fullMs[4];
static unsigned halfSteps,volumeChanges,lastVolume,lastBoost,mutedMs,activeMs;
static inline void setVolume(unsigned percent) {
    atomic_store(&targetVolume,percent<=100 ? percent : 0);
}
static inline void setMix(SoundSettings settings) {
    unsigned v=settings.volume,b=settings.boost;
    if (settings.muted || v>100 || b>3 || !playMode) {
        setVolume(settings.muted || b>3 ? 0 : v);
        return;
    }
    // Publish the pair atomically. The low byte holds the slider.
    atomic_store(&targetVolume,v | (b<<8));
}
static inline bool shouldDrain(void) { return atomic_load(&manualStop); }
static inline unsigned sessionMs(void) { return playMode ? PlayMs : TrialMs; }

static inline int32_t unpackSample(const uint8_t *p) {
    int32_t v=p[0] | (p[1]<<8) | (p[2]<<16);
    return (v&0x800000) ? v-0x1000000 : v;
}

// Measure exactly the packed data handed to the transport. These counts
// cover generated packets. Check completed separately for USB success.
enum { ClosingBucket=TrialMs/1000+1 };
typedef struct {
    uint64_t energy[2];
    unsigned peak[2],packets,nonzero;
} Levels;
static Levels levels[ClosingBucket+1];

static inline void measurePacket(const uint8_t *p,unsigned ms) {
    unsigned n=playMode ? 1+ms/1000 :
               ms<SpeakerDuration ? 0 : ms>=EndReference ? ClosingBucket : 1+ms/1000;
    // Keep detailed telemetry bounded even after hours of gameplay.
    if (playMode && ms>=TrialMs) {
        for (unsigned i=0;i<288;i++) if (p[i]) { activeMs++;break; }
        return;
    }
    Levels *s=&levels[n];
    bool active=false;
    for (unsigned i=0;i<2*PcmPerMs;i++,p+=3) {
        int32_t v=unpackSample(p);
        unsigned mag=(unsigned)(v<0 ? -v : v);
        if (mag) active=true;
        if (mag>s->peak[i%2]) s->peak[i%2]=mag;
        s->energy[i%2]+=(uint64_t)mag*mag;
    }
    s->packets++;
    s->nonzero+=active;
    if (n && n!=ClosingBucket) activeMs+=active;
}

// Run after the USB and recorder teardown, never on the packet deadline.
static inline void reportLevels(void) {
    for (unsigned i=0;i<=ClosingBucket;i++) {
        const Levels *s=&levels[i];
        if (!s->packets) continue;
        const char *kind=i==0 ? "opening" : i==ClosingBucket ? "closing" : "game";
        unsigned start=i==0 ? 0 : i==1 && !playMode ? SpeakerDuration :
                       i==ClosingBucket ? EndReference : (i-1)*1000;
        double frames=s->packets*PcmPerMs;
        recordLab("out=%s ms=%u packets=%u nonzero=%u peak=%u,%u rms=%u,%u",
                  kind,start,s->packets,s->nonzero,s->peak[0],s->peak[1],
                  (unsigned)sqrt(s->energy[0]/frames),(unsigned)sqrt(s->energy[1]/frames));
    }
}

// pcmPacket provides signed PCM24 at 1/32 gain. Raise quiet material to
// 1/8, limiting both channels together to the measured Lab pulse peak.
// Reduce gain before the loud packet, recover over subsequent packets.
static uint32_t gain=GameGain;
static inline void resetOutput(void) {
    gain=GameGain;
    volumeChanges=mutedMs=activeMs=0;
    unsigned control=atomic_load(&targetVolume);
    lastVolume=control&255;
    lastBoost=control>>8;
    halfSteps=2*(lastVolume<DefaultVolume ? lastVolume : DefaultVolume);
    memset(levels,0,sizeof levels);
    memset(fullMs,0,sizeof fullMs);
}
// 25% retains the 0.1.2 signal. Increases ramp by 0.5 percentage points
// per millisecond. Decreases and mute apply to the next generated packet.
static inline void applyVolume(uint8_t *out,bool reference) {
    unsigned control=atomic_load(&targetVolume);
    unsigned level=control&255, boost=control>>8;
    if (level!=lastVolume || boost!=lastBoost) {
        volumeChanges++;
        lastVolume=level;
        lastBoost=boost;
    }
    // Boost follows the limiter. At 8x, both channels remain bounded
    // to 166000 * 4 * 8 = 5312000, below signed PCM24 full scale.
    unsigned v=level<<boost;
    halfSteps=halfSteps<2*v ? halfSteps+1 : 2*v;
    if (playMode && level==100 && halfSteps==2*v) fullMs[boost]++;
    if (!halfSteps) { mutedMs++;memset(out,0,288);return; }
    if (halfSteps==2*DefaultVolume || (reference && halfSteps>2*DefaultVolume)) return;
    for (unsigned i=0;i<96;i++,out+=3) {
        int32_t sample=unpackSample(out);
        uint32_t bits=(uint32_t)(sample*(int64_t)halfSteps/(2*DefaultVolume));
        out[0]=(uint8_t)bits;
        out[1]=(uint8_t)(bits>>8);
        out[2]=(uint8_t)(bits>>16);
    }
}
static inline void gameLevel(uint8_t *out,unsigned ms) {
    uint32_t peak=0;
    for (unsigned i=0;i<288;i+=3) {
        int32_t v=unpackSample(out+i);
        uint32_t mag=(uint32_t)(v<0 ? -v : v);
        if (mag>peak) peak=mag;
    }
    uint32_t ceiling=peak>ReferencePeak/4 ?
        (uint32_t)((uint64_t)ReferencePeak*Unity/peak) : GameGain;
    if (gain<ceiling) gain+=(ceiling-gain+99)/100;
    else gain=ceiling;

    for (unsigned j=0;j<PcmPerMs;j++) {
        unsigned start=(ms-(playMode ? 0 : SpeakerDuration))*PcmPerMs+j;
        unsigned end=((playMode ? PlayMs : EndReference)-ms)*PcmPerMs-j-1;
        unsigned fade=start<PcmFade ? start : end<PcmFade ? end : PcmFade;
        for (unsigned ch=0;ch<2;ch++,out+=3) {
            int64_t v=unpackSample(out);
            uint32_t bits=(uint32_t)(v*gain*fade/(Unity*PcmFade));
            out[0]=(uint8_t)bits;
            out[1]=(uint8_t)(bits>>8);
            out[2]=(uint8_t)(bits>>16);
        }
    }
}
