// SPDX-License-Identifier: GPL-2.0-or-later
// Simulate one report per millisecond, including the initial scheduling lead.
#include "../../probes/studio-formats/speaker.h"
#include <assert.h>
typedef uint32_t u32,Result;
typedef struct { u32 res,xferId,requestedSize,transferredSize; uint64_t id; } UsbHsXferReport;
static unsigned completed,hz=48000,posted,fault,generated;
static int play;
static struct { int eventXfer; } ep;
static uint8_t packets[QueueDepth][4096];
static uint64_t ticks;
static uint64_t labNow(void) { return ticks; }
static void recordLab(const char *fmt,...) { (void)fmt; }
static bool foreground(void) { return fault!=1 || posted<100; }
static void svcSleepThread(long ns) { ticks+=ns/1000000; }
static void armDCacheFlush(void *b,unsigned n) { (void)b; assert(n==4096); }
static Result usbHsIfGetCurrentFrame(void *p,u32 *val) {
    assert(p==&play);
    *val=(2013+ticks)%2048;
    return 0;
}
static Result usbHsEpBatchBufferAsync(void *p,uint8_t *data,u32 *size,int n,
        uint64_t tag,int opt,u32 frame,u32 *id) {
    assert(p==&ep && n==1 && opt==0 && *size==288 && posted-completed<6);
    assert(tag==1+posted && frame==(2045+posted)%2048);
    if (generated) assert(data[0]==(uint8_t)posted);
    *id=++posted;
    return 0;
}
static Result eventWait(int *ev,long ns) {
    assert(ev==&ep.eventXfer && ns==150000000);
    ticks+=completed?1:16;
    return fault==2 && completed==2600;
}
static void eventClear(int *ev) { (void)ev; }
static Result usbHsEpGetXferReport(void *p,UsbHsXferReport *r,u32 n,u32 *count) {
    assert(p==&ep && n==6);
    *count=1;
    *r=(UsbHsXferReport){0,completed+1,288,288,completed+1};
    if (completed==10 && fault==3) --r->transferredSize;
    return 0;
}
#include "../../probes/studio-formats/transfer.h"
static unsigned generate(uint8_t *out,unsigned rate,unsigned ms) {
    assert(rate==48000 && generated==ms);
    if (fault==4 && ms==25) return 0;
    out[0]=(uint8_t)generated++;
    return 288;
}
static bool drain(void) {
    return fault==5 || (fault==6 && posted>=6) || (fault==7 && posted>=300) ||
           (fault==8 && posted>=2);
}
static bool deliver(void) { return streamPackets(30000,generate,drain); }
int main(void) {
    assert(deliver());
    assert(completed==30000 && posted==30000 && generated==30000);
    for (fault=1;fault<=4;fault++) {
        ticks=generated=posted=completed=0;
        assert(!deliver() && completed<30000);
        if (fault==1) assert(posted==100);
        if (fault==2) assert(completed==2600);
        if (fault==3) assert(completed==10);
        if (fault==4) assert(posted==25);
    }
    for (fault=5;fault<=7;fault++) {
        ticks=generated=posted=completed=0;
        assert(deliver() && completed==posted && generated==posted);
        assert(posted==(fault==5 ? 0u : fault==6 ? 6u : 300u));
    }
    // Closing the application in the middle of priming must not request
    // any more samples once the monitor has reported the transition.
    ticks=generated=posted=completed=0;
    assert(deliver() && generated==2 && completed==2 && posted==2);
    puts("30,000 packets, rollover, stop, timeout, short write and capture error passed.");
}
