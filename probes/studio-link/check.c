// SPDX-License-Identifier: GPL-2.0-or-later
#include "link_test.h"
#include <assert.h>

static LinkTest t;
static Port p;
static uint64_t ms;
static LinkAction fail;
static unsigned hits[ExitDP+1];
static uint8_t reply[5], prior[5];
static bool changed;
static uint32_t failure;

uint32_t linkPerform(LinkAction a, uint8_t bytes[5], uint8_t pin) {
    assert(linkCanAct(&t,&p,a,pin));
    assert(++hits[a] == 1);
    if (a==fail) return failure;
    if (bytes) {
        memcpy(bytes,a==ReadBefore?prior:reply,5);
        if (changed && a==ConfirmCaps) bytes[3]^=8;
    }
    return 0;
}
static void tick(bool press, bool cancel) {
    linkStep(&t,&p,ms,press,cancel);
    ms+=50;
}
static void waitTicks(int n) { while (n-->0) tick(false,false); }
static void reset(void) {
    memset(hits,0,sizeof(hits));
    memset(prior,0,5);
    memcpy(reply,(uint8_t[]){4,0x45,8,4,0},5);
    t=(LinkTest){0}; p=(Port){0};
    ms=0; changed=false; fail=NoAction; failure=1;
    waitTicks(18);
    assert(t.phase==WaitHost);
    p=(Port){.power={2,0,5000,500,0x02019032,0x12000000},
             .data=1,.status=0x96f0,.dp=0x4000};
}
static void start(void) {
    tick(true,false);
    waitTicks(42);
    assert(t.phase==Armed && !hits[Enter]);
    tick(true,false);
    p.status&=~0x70;
}
static void run(void) {
    start();
    waitTicks(6);
    p.dp=0x808a;
    waitTicks(9);
    p.dp=0x4000;
    waitTicks(30);
    assert(t.phase==Finished);
    tick(true,false);
}

int main(void) {
    for (unsigned mask=0; mask<256; ++mask) {
        uint8_t expected=(mask&0xc0)?0:(mask&4)?4:(mask&8)?8:0;
        assert(linkPin((uint8_t[]){4,0x45,8,mask,0})==expected);
        assert(linkPin((uint8_t[]){4,5,mask,4,0})==expected);
    }
    assert(!linkPin((uint8_t[]){4,255,255,255,255}));
    assert(!linkPin((uint8_t[]){3,5,4,8,0}));
    assert(!linkPin((uint8_t[]){4,6,4,8,0}));
    assert(!linkPin((uint8_t[]){4,0x45,4,0,0}));

    reset(); run();
    assert(t.ready_seen && t.pin==4 && hits[ExitDP] && strstr(t.cleanup,"are off"));
    reset(); reply[3]=8; run(); assert(t.ready_seen && t.pin==8);
    reset(); reply[3]=0; run(); assert(!hits[SetPins] && hits[ExitDP]);
    reset(); changed=true; run(); assert(!hits[Configure] && !hits[SetPins]);
    reset(); memcpy(prior,reply,5); p.status&=~0x70; run(); assert(!hits[SetPins]);
    reset(); fail=Enter; failure=Skipped; run(); assert(!t.attempted && !hits[ExitDP]);
    for (LinkAction a=ReadBefore; a<=ExitDP; ++a) {
        reset(); fail=a; run();
        assert(hits[a]);
        if (a<ExitDP) assert(!t.ready_seen);
        if (a==ReadBefore) assert(!hits[Enter] && !hits[ExitDP]);
        else assert(hits[ExitDP]);
        if (a==ExitDP) assert(strstr(t.cleanup,"failed"));
    }
    reset(); p.status=0x4df0; p.data=2; p.power.power=1; waitTicks(90);
    tick(true,false); assert(!hits[Enter]);
    reset(); p.dp=0x808a; waitTicks(60); tick(true,false); assert(!hits[Enter]);
    reset(); p.status|=1; waitTicks(60); tick(true,false); assert(!hits[Enter]);
    for (int i=0; i<10; ++i) {
        reset(); start();
        if (i==0) p.status^=0x800;
        if (i==1) p.rc=7;
        if (i==2) p.mode=1;
        if (i==3) p.cradle=1;
        if (i==4) p.power.rdo^=1;
        if (i==5) p.status=0x70;
        if (i==6) ms+=1000;
        if (i==7) p.status|=1;
        if (i==8) p.power.pdo^=1;
        if (i==9) t.interrupted=true;
        waitTicks(20);
        assert(t.phase==Finished && !hits[SetPins] && !hits[ExitDP]);
    }
    reset(); start(); tick(false,true); waitTicks(10);
    assert(hits[ExitDP] && !hits[SetPins]);
    reset(); start(); p.status|=0x2000; waitTicks(60);
    assert(!hits[SetPins] && !hits[ExitDP] && t.phase==Finished);
    reset(); start(); waitTicks(8); p.dp=0x808a; waitTicks(2); p.dp=0x800a;
    waitTicks(100);
    assert(!t.ready_seen && hits[ExitDP] && strstr(t.cleanup,"unconfirmed"));
    puts("Passed pin selection, activation guards, one-shot negotiation, cancellation, lost port and cleanup tests.");
}
