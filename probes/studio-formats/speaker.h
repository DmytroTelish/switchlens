// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "formats.h"

// Only the Studio Display configuration checked on both hosts. AudioControl
// interface 2 is read-only. Never select settings on an input interface.
static inline bool speakerInterface(Candidate c,uint32_t device,unsigned num) {
    if (c.num!=num || c.device!=device || c.vid!=0x05ac || c.pid!=0x1114 ||
        c.cfg!=1 || c.cls!=1 || c.protocol!=32 || c.alt) return false;
    return (num==4 && c.sub==2) || (num==2 && c.sub==1);
}
static inline bool knownFormat(Format f) {
    return f.pcm && f.channels==2 && f.bits==24 && f.slot==3 && f.alt==1 &&
        f.out==2 && f.packet==576 && f.interval==4;
}
static inline bool rateOK(unsigned rate) {
    return rate==48000 || rate==96000 || rate==44100 || rate==88200;
}

enum { SpeakerDuration=600, QueueDepth=6, FrameMask=2047 };
// Verify that the observed bus counter uses 1 ms frames before using an
// absolute frame number. No retry or parameter sweep on a failed transfer.
static inline bool framePace(unsigned a,unsigned b,uint64_t elapsed) {
    unsigned advance=(b-a)&FrameMask;
    return a<=FrameMask && b<=FrameMask && elapsed>=12 && elapsed<=40 &&
           advance+2>=elapsed && advance<=elapsed+2;
}
static inline unsigned scheduledFrame(unsigned last,unsigned packet) {
    return (last+16+packet)&FrameMask;
}
// A single high-speed interval 4 packet occupies one millisecond.
// Signed PCM24, little endian, -34 dBFS maximum, one pulse per side.
static inline unsigned packetPCM(uint8_t *out,unsigned rate,unsigned ms) {
    if (ms>=SpeakerDuration || !rateOK(rate)) return 0;
    unsigned pos=0;
    for (unsigned k=ms*rate/1000;k<(ms+1)*rate/1000;k++) {
        double t=k/(double)rate;
        if (ms>=SpeakerDuration/2) t-=0.3;
        double envelope=t<0.04 || t>=0.26?0:t<0.05?(t-0.04)*100:t>0.25?(0.26-t)*100:1;
        int32_t v=(int32_t)(166000*envelope*sin(6.283185307179586*550*t));
        for (unsigned ch=0;ch<2;ch++) {
            uint32_t sample=(ch==(unsigned)(ms>=SpeakerDuration/2))?(uint32_t)v:0;
            for (unsigned j=0;j<3;j++) out[pos++]=(uint8_t)(sample>>(8*j));
        }
    }
    return pos;
}

typedef enum { NoFailure,Claim,Layout,ReadClock,Select,ActiveCheck,ConfirmClock,
               OpenPlayback,Send,ClosePlayback,Restore,IdleCheck,Release } Step;
static inline bool speakerTrial(bool pressed,bool (*action)(Step)) {
    if (!pressed || !action(Claim)) return false;
    bool ok=action(Layout);
    if (!action(ReadClock)) ok=false;
    if (ok) {
        // A failed selection can still change the device. Restore even then.
        ok=action(Select) && action(ActiveCheck) && action(ConfirmClock) && action(OpenPlayback);
        if (ok) {
            ok=action(Send);
            if (!action(ClosePlayback)) ok=false;
        }
        if (!action(Restore)) ok=false;
        if (!action(IdleCheck)) ok=false;
    }
    action(Release);
    return ok;
}

static inline bool speakerLayout(const uint8_t *b,size_t size) {
    FormatSet fs;
    if (!parseFormats(b,size,4,&fs) || fs.n!=1 || !knownFormat(fs.v[0])) return false;
    bool ac=false,as=false;
    unsigned terminal=0,clock=0,link=0,data=0,idle=0;
    // parseFormats validated every length and each interface descriptor.
    const size_t limit=audioLimit(b,size);
    for (size_t i=9;i<limit;i+=b[i]) {
        const uint8_t *p=b+i;
        if (p[1]==4) {
            ac=p[2]==2 && !p[3] && p[5]==1 && p[6]==1 && p[7]==32;
            bool stream=p[2]==4 && p[5]==1 && p[6]==2 && p[7]==32;
            as=stream && p[3]==1 && p[4]==1;
            if (stream && !p[3] && !p[4]) idle++;
        } else if (ac && p[1]==36) {
            if (p[0]==17 && p[2]==2 && p[3]==1 && p[4]==1 && p[5]==1 &&
                p[7]==41 && p[8]==2) terminal++;
            if (p[0]==8 && p[2]==10 && p[3]==41 && (p[5]&1)) clock++;
        } else if (as) {
            if (p[1]==36 && p[0]==16 && p[2]==1 && p[3]==1) link++;
            if (p[1]==5 && p[0]==7 && p[2]==2 && p[3]==13) data++;
        }
    }
    return terminal==1 && clock==1 && link==1 && data==1 && idle==1;
}

typedef struct { bool busy; uint64_t tag; uint32_t id,bytes; } Slot;
static inline bool completePacket(Slot *slots,uint32_t id,uint64_t tag,unsigned requested,unsigned sent) {
    for(unsigned i=0;i<QueueDepth;i++) {
        Slot *s=slots+i;
        if(s->busy && s->tag==tag && s->id==id && requested==s->bytes && sent==s->bytes) {
            s->busy=false;
            return true;
        }
    }
    return false;
}
