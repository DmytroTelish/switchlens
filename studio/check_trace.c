// SPDX-License-Identifier: GPL-2.0-or-later
#include "trace.h"
#include "engine.h"
#include <assert.h>

// Exercise the service's wake path with the clock and SD flag supplied by the host.
static Engine engine;
static Input in;
static unsigned elapsed,transition;
static int after;
static TraceQueue records;
static bool suspended(void) { return elapsed>=transition; }
static void delay(unsigned ms) {
    assert(!suspended() && ms>0 && elapsed+ms<=2500);
    elapsed+=ms;
}
static int option(const char *path) {
    assert(!suspended() && !strcmp(path,"enabled.flag"));
    return elapsed>=2400 ? after : 1;
}
static void recordWakeEvent(const char *name,uint32_t rc,unsigned a,unsigned b,unsigned c,unsigned d) {
    tracePush(&records,(TraceRow){elapsed,6,name,rc,a,b,c,d});
}
#define ENABLE_PATH "enabled.flag"
#include "settle.h"

static void startWake(unsigned stop) {
    engine=(Engine){.stage=Playing,.owned=true,.was_playing=true,.sleeping=true};
    in=(Input){.woke=true,.enabled=true};
    records=(TraceQueue){0};
    elapsed=0;
    transition=stop;
    after=1;
}
static void checkSettle(void) {
    TraceRow row;
    // PSC generation changed 1936-1949 ms after the raw sample on three boots.
    const unsigned stops[]={1936,1940,1949,1,2499,2500};
    for (unsigned i=0;i<sizeof(stops)/sizeof(*stops);i++) {
        startWake(stops[i]);
        assert(!settleWake(0,10));
        assert(!in.normal_wake && elapsed>=stops[i] && elapsed-stops[i]<50);
        assert(in.woke && engine.sleeping && engine.was_playing && engine.owned);
        assert(tracePop(&records,&row) && !strcmp(row.event,"wake_raw") && row.a==10);
        assert(tracePop(&records,&row) && !strcmp(row.event,"settle_start"));
        assert(tracePop(&records,&row) && !strcmp(row.event,"settle_cancel"));
    }
    for (int flag=-1;flag<=1;flag++) {
        startWake(UINT32_MAX);
        after=flag;
        assert(settleWake(0,10));
        assert(!in.normal_wake && elapsed==2500 && in.enabled==(flag==1));
        assert(tracePop(&records,&row) && !strcmp(row.event,"wake_raw"));
        assert(tracePop(&records,&row) && !strcmp(row.event,"settle_start"));
        assert(tracePop(&records,&row) && !strcmp(row.event,"settle_end"));
    }
    const unsigned immediate[]={1,2,0,0x800a};
    for (unsigned i=0;i<sizeof(immediate)/sizeof(*immediate);i++) {
        startWake(UINT32_MAX);
        assert(settleWake(0,immediate[i]) && elapsed==0);
        assert(in.normal_wake==(immediate[i]==1));
    }
    startWake(UINT32_MAX);
    in.normal_wake=true;
    assert(settleWake(42,1) && elapsed==0 && !in.normal_wake);
    assert(tracePop(&records,&row) && row.rc==42 && !row.a);
    assert(settleWake(42,10) && elapsed==0);
    engine.owned=false;
    assert(settleWake(0,10) && elapsed==0);
    engine.owned=true;
    engine.was_playing=false;
    assert(settleWake(0,10) && elapsed==0);
    engine.was_playing=true;
    in.enabled=false;
    assert(settleWake(0,10) && elapsed==0);
    startWake(0);
    assert(!settleWake(0,1) && elapsed==0 && !in.normal_wake);
    assert(!settleWake(0,10) && elapsed==0);
    startWake(1940);
    engine=(Engine){.stage=WatchingPort,.sleeping=true,.sink_resume=true};
    assert(!settleWake(0,10) && engine.sink_resume && engine.sleeping);
    transition=UINT32_MAX;
    assert(settleWake(0,1) && in.normal_wake && engine.sink_resume);
}
int main(void) {
    checkSettle();
    TraceQueue q={0};
    TraceRow out;
    assert(!tracePop(&q,&out));
    for (unsigned pass=0;pass<3;pass++) {
        for (unsigned i=0;i<TraceCount;i++)
            tracePush(&q,(TraceRow){UINT64_C(5000000000)+i,pass,"psc",0,2,i,0,0});
        tracePush(&q,(TraceRow){.event="excess"});
        assert(traceLost(&q)==1 && !traceLost(&q));
        for (unsigned i=0;i<TraceCount;i++) {
            assert(tracePop(&q,&out));
            assert(out.ms==UINT64_C(5000000000)+i && out.generation==pass &&
                   !strcmp(out.event,"psc") && out.a==2 && out.b==i);
        }
        assert(!tracePop(&q,&out));
    }
    char line[140];
    assert(traceLine(line,sizeof(line),&(TraceRow){5000000000ULL,3,"psc",0xf0123,2,0x123,7,0}));
    assert(!strcmp(line,"5000000000,3,psc,000F0123,2,291,7,0\n"));
    assert(!traceLine(line,8,&out));
    assert(wakeSetting(0,0)==0 && wakeSetting(0,1)==0 &&
           wakeSetting(0,2)==1 && wakeSetting(0,3)==1 && wakeSetting(1,3)==2);
    assert(clockGap(100,130,true)==30 && clockGap(130,100,true)==UINT32_MAX);
    assert(clockGap(100,130,false)==UINT32_MAX && clockGap(-1,5,true)==UINT32_MAX);
    puts("Passed trace order, overflow, timestamps, clock, AC wake setting, transient wake guard and CSV format.");
}
