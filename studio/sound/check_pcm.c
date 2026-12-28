// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include <stdio.h>
#include "pcm.h"

static int16_t samples[5000*2];
static uint8_t packet[288];
static PcmQueue q;

static void silence(void) {
    memset(packet,0xff,sizeof packet);
    assert(!pcmPacket(&q,packet));
    for (size_t i=0;i<sizeof packet;i++) assert(!packet[i]);
}

static int32_t sample(unsigned i) {
    const uint8_t *b=packet+3*i;
    return b[0]+256*b[1]+65536*(b[2]-(b[2]>=128 ? 256 : 0));
}

static void wipe(void) {
    pcmWipe(&q);
    for (size_t i=0;i<sizeof q;i++) assert(!((const uint8_t *)&q)[i]);
}

static void formatAndRestart(void) {
    silence();
    for (int i=0;i<1536;i++) {
        samples[2*i]=INT16_MIN;
        samples[2*i+1]=INT16_MAX;
    }
    for (int trial=1;trial<=2;trial++) {
        pcmFeed(samples,1024,&q);
        silence();
        pcmFeed(samples+2048,511,&q);
        silence();
        assert(q.available==1535);
        pcmFeed(samples+3070,1,&q);
        assert(q.available==1536 && q.peak==32768);
        assert(pcmPacket(&q,packet) && !sample(0) && !sample(1));
        assert(sample(94)<0 && sample(95)>0);
        assert(pcmPacket(&q,packet));
        assert(sample(0)==-131072 && sample(1)==131068);
        const uint8_t full[]={0x00,0x00,0xfc,0xf8,0xff,0x03};
        for (int i=2;i<32;i++) {
            assert(pcmPacket(&q,packet));
            for (int j=0;j<48;j++) assert(!memcmp(packet+6*j,full,sizeof full));
        }
        assert(!q.available && q.frames==(uint32_t)(trial*1536) && !q.dropped);
        silence();
    }
    assert(q.silence==7);
    wipe();
}

static void discardStaleAudio(void) {
    pcmFeed(samples,1024,&q);
    for (int i=0;i<48;i++) silence();
    assert(q.available==0 && q.dropped==1024);
    memset(samples,0,sizeof samples);
    pcmFeed(samples,1537,&q);
    for (int i=0;i<32;i++) {
        assert(pcmPacket(&q,packet)); // Real PCM silence is different from a USB underrun.
        for (size_t j=0;j<sizeof packet;j++) assert(packet[j]==0);
    }
    assert(q.available==1);
    silence();
    assert(!q.available && q.dropped==1025 && q.frames==2561 && q.silence==49);
    wipe();
}

static void newestFramesSurviveOverflow(void) {
    for (int i=0;i<5000;i++) {
        samples[2*i]=(int16_t)i;
        samples[2*i+1]=(int16_t)-i;
    }
    for (int split=0;split<=4000;split+=1000) {
        pcmFeed(samples,split,&q);
        pcmFeed(samples+2*split,5000-split,&q);
        assert(q.available==4096 && q.dropped==904 && q.frames==5000 && q.peak==4999);
        for (int i=0;i<85;i++) {
            assert(pcmPacket(&q,packet));
            if (i<2) continue;
            for (int j=0;j<48;j++) {
                int index=904+48*i+j;
                assert(sample(2*j)==index*8 && sample(2*j+1)==-index*8);
            }
        }
        assert(q.available==16);
        pcmFeed(samples,1024,&q);
        assert(pcmPacket(&q,packet));
        assert(sample(30)==4999*8 && sample(32)==0 && sample(34)==8);
        pcmFeed(samples,4096,&q);
        assert(q.available==4096 && q.dropped==1896);
        assert(pcmPacket(&q,packet) && sample(2)==0); // Restart ramp after a jump.
        wipe();
    }
}

int main(void) {
    formatAndRestart();
    discardStaleAudio();
    newestFramesSurviveOverflow();
    puts("PCM passed stereo PCM24 gain, fade, priming, idle timeout, wrap, overflow and wipe.");
}
