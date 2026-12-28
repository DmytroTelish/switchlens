// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine.h"
#include "contract.h"
#include "trace.h"
#include <assert.h>
#include <stdlib.h>

static Input in;
static Engine engine;
static bool quiet;
static unsigned reads,interrupt_at,fail_reg;
static uint8_t offer_len,pdo_len,rdo_len;
static uint32_t pdo,rdo;
static uint16_t final_status,final_dp;
static TraceQueue logq;

// No policy or USB-C command is permissible during a diagnostic.
uint32_t linkPerform(LinkAction a,uint8_t b[5],uint8_t pin) {
    (void)a; (void)b; (void)pin; abort();
}
uint32_t studioPolicy(uint8_t policy) { (void)policy; abort(); }
uint32_t studioRoute(uint8_t route) { (void)route; abort(); }

static bool suspended(void) { return quiet; }
static void recordWakeEvent(const char *name,uint32_t rc,unsigned a,unsigned b,unsigned c,unsigned d) {
    tracePush(&logq,(TraceRow){0,0,name,rc,a,b,c,d});
}
static uint32_t readReg(uint8_t reg,uint8_t *out,uint8_t n) {
    assert(!quiet);
    if (++reads==interrupt_at) quiet=true;
    if (reg==fail_reg) return 41;
    if (reg==8) {
        assert(n==29 && in.port.data!=1);
        // Four offers seen in the powered Studio Lab trace.
        memcpy(out,(uint8_t[]){offer_len,0x2c,0x91,1,0x2f,0x2c,0xd1,2,0,
                  0x2c,0xb1,4,0,0xd6,0x41,6,0},17);
    } else if (reg==0x28 || reg==0x2b) {
        assert(n==5);
        out[0]=reg==0x28 ? pdo_len:rdo_len;
        uint32_t word=reg==0x28 ? pdo:rdo;
        for (int i=0;i<4;i++) out[i+1]=(uint8_t)(word>>(8*i));
    } else {
        assert((reg==3 || reg==0x18) && n==2);
        unsigned word=reg==3 ? (reads==1 ? in.port.status:final_status):final_dp;
        out[0]=(uint8_t)word;
        out[1]=(uint8_t)(word>>8);
    }
    return 0;
}
#include "sink_log.h"

static TraceRow take(const char *name) {
    TraceRow row;
    assert(tracePop(&logq,&row) && !strcmp(row.event,name));
    return row;
}
static void noRows(void) {
    TraceRow unused;
    assert(!tracePop(&logq,&unused) && !traceLost(&logq));
}
static void sample(void) {
    uint8_t initial[sizeof(in)],before[sizeof(engine)];
    memcpy(initial,&in,sizeof(in));
    memcpy(before,&engine,sizeof(engine));
    recordSink(0,&(Supply){.input=500});
    assert(!memcmp(&in,initial,sizeof(in)) && !memcmp(&engine,before,sizeof(engine)));
}
static void interruptions(void) {
    for (unsigned i=1;i<=6;i++) {
        reads=0; interrupt_at=i;
        recordCached(&in.port,true);
        assert(quiet && reads==i);
        TraceRow offer=take("sink_offer"),words=take("sink_words");
        assert(offer.rc==Skipped && !offer.a && words.rc==Skipped && !words.a && !words.b);
        quiet=false;
    }
    interrupt_at=0;
    for (unsigned i=0;i<4;i++) {
        reads=0; fail_reg=(unsigned[]){3,0x18,0x28,0x2b}[i];
        recordCached(&in.port,true);
        TraceRow offer=take("sink_offer"),words=take("sink_words");
        assert(offer.rc==(i<2 ? 41u:0u));
        assert(words.rc==41 && !words.a && !words.b && !words.c && !words.d);
    }
    fail_reg=0; reads=0; final_dp=0;
    recordCached(&in.port,true);
    assert(take("sink_offer").rc==Skipped && take("sink_words").rc==Skipped);
    final_dp=0x4000;
    for (unsigned i=0;i<=255;i++) {
        if (i==4) continue;
        reads=0; rdo_len=(uint8_t)i;
        recordCached(&in.port,true);
        assert(!take("sink_offer").rc);
        TraceRow words=take("sink_words");
        assert(words.rc==Skipped && !words.a && !words.b && !words.c && !words.d);
    }
    reads=0; rdo_len=4;
    noRows();
}

int main(void) {
    in=(Input){.enabled=true,.port={.status=0x4da0,.dp=0x4000}};
    final_status=0x4da0; final_dp=0x4000;
    offer_len=16; pdo_len=rdo_len=4;
    pdo=0x4b12c; rdo=0x3004b12c;
    interruptions();
    // All prior guard cases, including the 0x4da0 attached boot.
    Input boot=in;
    for (unsigned i=0;i<16;i++) {
        switch (i) {
            case 0: quiet=true; break;
            case 1: in.enabled=false; break;
            case 2: in.port.status|=0x2000; break;
            case 3: in.port.data=1; break;
            case 4: in.port.rc=1; break;
            case 5: in.port.mode=1; break;
            case 6: in.policy=2; break;
            case 7: in.port.status|=1; break;
            case 8: in.port.cradle=1; break;
            case 9: in.port.power.power=2; break;
            case 10: in.port.dp=0x808a; break;
            case 11: in.port.status|=8; break;
            case 12: in.policy_rc=1; break;
            case 13: in.sleeping=true; break;
            case 14: engine.stage=Handshaking; break;
            case 15: in.port.status=0x45e0; break;
        }
        sample();
        in=boot; quiet=false; engine.stage=WatchingPort;
    }
    noRows(); assert(!reads);

    sample();
    TraceRow battery=take("sink_psm"),offer=take("sink_offer");
    assert(!battery.rc && !battery.a && !battery.b && battery.d==500);
    assert(!offer.rc && offer.a==4 && offer.b==0x2f01912c && offer.c==1 && offer.d==1);
    TraceRow words=take("sink_words");
    assert(!words.rc && words.a==0x4b12c && words.b==0x3004b12c && words.c==0x4b12c && words.d==3);
    noRows();

    // Bad offer length, failed offer read and an out-of-bounds RDO
    // position cannot contribute a selected offer.
    for (int i=0;i<3;i++) {
        reads=0;
        offer_len=i==0 ? 29:16;
        fail_reg=i==1 ? 8:0;
        rdo=i==2 ? 0xf004b12c:0x3004b12c;
        sample();
        take("sink_psm"); offer=take("sink_offer"); words=take("sink_words");
        if (i<2) {
            assert(offer.rc==(i==0 ? Skipped:41));
            assert(!offer.a && !offer.b && !offer.c && !offer.d);
        }
        assert(!words.rc && words.a==pdo && words.b==rdo && !words.c && !words.d);
        noRows();
    }
    reads=0; rdo=0x3004b12c; pdo_len=3;
    sample();
    take("sink_psm"); assert(!take("sink_offer").rc);
    words=take("sink_words");
    assert(words.rc==Skipped && !words.a && !words.b && !words.c && !words.d);
    reads=0; pdo_len=4; final_status^=0x800;
    sample();
    take("sink_psm"); offer=take("sink_offer"); words=take("sink_words");
    assert(offer.rc==Skipped && !offer.a && words.rc==Skipped && !words.a);
    reads=0;
    for (unsigned k=0;k<15;k++) sample();
    noRows(); assert(!reads);

    // Source-side PDO/RDO refer to our output. Never label any
    // stale partner list in this role as incoming power.
    in=(Input){.enabled=true,.policy=2,.port={.status=0x9680,.dp=0x808a,.mode=1,.data=1,
       .power={2,0,5000,500,0x22019032,0x12000000}},
       .usb={.devices=1,.id=4,.vendor=AppleVendor,.product=StudioProduct}};
    engine=(Engine){.owned=true,.stage=Playing,.usb_id=4};
    final_status=0x9680; final_dp=0x808a;
    Input playing=in;
    for (unsigned i=0;i<9;i++) {
        switch(i) {
            case 0: in.usb.product++; break;
            case 1: in.usb.id++; break;
            case 2: in.usb.rc=1; break;
            case 3: in.usb.devices=2; break;
            case 4: in.port.power.voltage=15000; break;
            case 5: in.port.dp=0x4000; break;
            case 6: in.port.status|=0x2000; break;
            case 7: engine.owned=false; break;
            case 8: engine.stage=Restoring; break;
        }
        sample(); in=playing; engine.owned=true; engine.stage=Playing;
    }
    noRows(); assert(!reads);
    pdo=0x22019032; rdo=0x12000001;
    sample();
    words=take("host_words");
    assert(!words.rc && words.a==0x22019032 && words.b==0x12000001 &&
           words.c==0x22019032 && words.d==0x12000000);
    reads=0; sample(); noRows(); assert(!reads);

    in.port.power=(PowerState){1,1,15000,3000,0x4b12c,0x3004b12c};
    final_status=in.port.status=0x4680;
    sample(); noRows(); assert(!reads);
    in.port.allow_input_power=true;
    pdo=0x4b12c; rdo=0x3004b12c;
    sample();
    words=take("host_words");
    assert(!words.rc && words.a==0x4b12c && words.b==0x3004b12c &&
           words.a==words.c && words.b==words.d);
    reads=0; sample(); assert(!reads);
    noRows();
    puts("Passed cached contract, host direction, interrupted reads and diagnostic isolation checks.");
}
