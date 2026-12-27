// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <math.h>
#include <stdbool.h>

static inline bool outData(unsigned addr,unsigned attrs,unsigned bytes) {
    // Isochronous OUT data only. Exclude explicit feedback, IN and unused descriptors.
    return !(addr&0x80) && (addr&15) && (attrs&0x33)==1 && (bytes&0x7ff);
}
enum { ToneFrames=24000 };
static inline void makeTone(int16_t *buf) {
    for (int i=0;i<ToneFrames;i++) {
        const int chan=i/(ToneFrames/2);
        const int t=i%(ToneFrames/2);
        const int fade=t<480?t:t>=9600?0:t>9120?9600-t:480;
        buf[2*i+chan]=(int16_t)(1500.0*fade/480.0*sin(6.283185307179586*600*t/48000));
        buf[2*i+1-chan]=0;
    }
}
