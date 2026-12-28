// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include "capture.h"
#include "pcm.h"
#include "../../probes/studio-formats/speaker.h"
static PcmQueue q;
static uint64_t now;
static int fault;
static unsigned claims,stops,releases,packets,pumps;
static bool live(void) { return fault!=1; }
static bool foreground(void) { return fault!=6 || now<15; }
static uint64_t labNow(void) { return now; }
uint32_t captureStart(void) { return fault==2; }
uint32_t captureStop(void) { stops++;return fault==5; }
uint32_t capturePump(uint64_t wait,CaptureConsumer feed,void *ctx) {
    now+=wait/1000000;
    ++pumps;
    if (fault==3 || (fault==7 && !wait)) return 1;
    int16_t data[2048]={0};
    if (fault!=4) data[3]=2048;
    if (wait) feed(data,1024,ctx);
    return 0;
}
static bool action(Step s);
static bool streamPackets(unsigned count,unsigned (*next)(uint8_t *,unsigned,unsigned)) {
    uint8_t buf[288];
    assert(count==30000 && q.available>=1536);
    for (unsigned i=0;i<5;i++) {
        if (next(buf,fault==8?96000:48000,i)!=288) return false;
        packets++;
    }
    return true;
}
#include "trial.h"
static bool action(Step s) {
    if (s==Claim) claims++;
    if (s==Release) releases++;
    return s!=Send || deliver();
}
int main(void) {
    for (fault=0;fault<9;fault++) {
        q=(PcmQueue){0}; now=claims=stops=releases=packets=pumps=0;
        bool ok=trySound();
        assert(ok==(fault==0));
        assert(stops==(unsigned)(fault!=1 && fault!=2));
        assert(claims==releases && claims==(unsigned)(fault==0 || fault==5 || fault>=7));
        if (fault==4) assert(now==45000);
        if (!fault) assert(packets==5 && pumps>=7);
        if (fault==7 || fault==8) assert(!packets);
    }
    puts("Audible feed required, 45s silence timeout, 48kHz only and capture teardown passed.");
}
