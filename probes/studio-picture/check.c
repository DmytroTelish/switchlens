// SPDX-License-Identifier: GPL-2.0-or-later
#include "picture.h"
#include <assert.h>
#include <stdio.h>

static unsigned reads, writes, resets, errors;
static uint8_t policy;
static uint64_t now, abort_at;
static uint64_t clockMs(void) { return now; }
static uint64_t switch_at;
static bool inConsole(void) { return now>=switch_at; }
static bool cancelled(void) { return now>=abort_at; }
static void pauseMs(unsigned ms) { now+=ms; }
static uint32_t readPolicy(uint8_t *v) {
    ++reads;
    *v=PicUnknown;
    if ((errors==1 && reads==1) || (errors==2 && reads==2) ||
        (errors==3 && reads>=3)) return 123;
    if (errors==8 && reads==3) policy=1;
    *v=policy;
    return 0;
}
static uint32_t setPolicy(uint8_t v) {
    ++writes;
    if (v==PicTV) {
        assert(writes==1 && policy==PicAuto);
        if (errors==4) return 44;
        policy=v;
        if (errors==5) return 55;
    } else {
        assert(v==PicAuto && writes>1);
        ++resets;
        if (errors==6 || (errors==7 && resets==1)) return 66;
        policy=v;
    }
    return 0;
}
static PictureReport simulate(unsigned faults, uint8_t initial, unsigned stop) {
    reads=writes=resets=now=0;
    errors=faults; policy=initial; abort_at=stop;
    return runPicture();
}

int main(void) {
    PictureReport s=simulate(0,0,20000);
    assert(s.end-s.start==10000 && !s.final_rc && policy==0 && writes==2 && s.during==2);
    for (unsigned stop=0;stop<10000;stop+=17) {
        s=simulate(0,0,stop);
        assert(policy==0 && (stop?writes==2:writes==0) && s.end<=stop+20);
    }
    for (unsigned i=1;i<256;++i) {
        s=simulate(0,i,20000);
        assert(!writes && policy==i && s.tv_rc==PicSkipped);
    }
    s=simulate(1,0,20000); assert(!writes && s.initial_rc);
    s=simulate(2,0,20000); assert(!policy && s.during_rc && !s.end);
    s=simulate(3,0,20000); assert(!policy && s.final_rc && resets==3);
    s=simulate(4,0,20000); assert(!policy && s.tv_rc && !s.end);
    s=simulate(5,0,20000); assert(!policy && s.tv_rc && !s.end && resets==1);
    s=simulate(6,0,20000); assert(policy==2 && s.after==2 && resets==3);
    s=simulate(7,0,20000); assert(!policy && !s.after && resets==2);
    s=simulate(8,0,20000); assert(policy==1 && s.after==1 && !resets);
    switch_at=4340;
    s=simulate(0,0,20000);
    assert(s.view==4340 && s.end==14340 && policy==0);
    switch_at=18000;
    s=simulate(0,0,20000);
    assert(s.end==15000 && s.view==5000 && !policy);
    s=simulate(0,0,1000);
    assert(s.end==1000 && !policy);
    puts("Passed timer, cancellation, policy preconditions, failed writes, readback and restore tests.");
}
