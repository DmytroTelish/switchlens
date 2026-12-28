// SPDX-License-Identifier: GPL-2.0-or-later
#include "trace.h"
#include <assert.h>
int main(void) {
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
    puts("Passed trace order, overflow, timestamps, clock source, AC wake setting and CSV format.");
}
