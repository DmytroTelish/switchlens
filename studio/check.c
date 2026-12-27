// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine.h"
#include "power.h"
#include "shared.h"
#include <assert.h>

typedef struct { unsigned dp_commands,tv_requests,restores,exits,route_changes; bool active; } Counts;
static Counts c;
static Engine e;
static Input in;
static uint64_t tick;
static unsigned reject, bad_pin;
uint32_t linkPerform(LinkAction a,uint8_t b[5],uint8_t pin) {
    assert(linkCanAct(&e.link,&in.port,a,pin));
    assert(displayMatch(&in));
    if (a==Enter || a==SetPins || a==Configure || a==ExitDP) c.dp_commands++;
    if (a==Enter && reject==1) return Skipped;
    if (a==ReadCaps || a==ConfirmCaps) memcpy(b,(uint8_t[]){4,0x45,0,bad_pin?8:0x14,0},5);
    if (a==Configure) in.port.dp=0x808a;
    if (a==ExitDP) { c.exits++; in.port.dp=0x4000; }
    return 0;
}
uint32_t studioPolicy(uint8_t value) {
    if (value==2) {
        c.tv_requests++;
        if (reject==2) return 42;
    } else {
        assert(value==0);
        c.restores++;
        if (reject==3 && c.restores==1) return 41;
        in.port.mode=0;
    }
    in.policy=value;
    return 0;
}
uint32_t studioRoute(uint8_t target) {
    assert(target && target<5);
    c.route_changes++;
    if (reject==4 && target==TVRoute && c.route_changes==2) return 43;
    in.audio=target;
    return 0;
}
static void advance(unsigned ms) {
    for (unsigned i=0;i<ms;i+=50) {
        step(&e,&in,tick);
        tick+=50;
        c.active=e.stage==Playing;
    }
}
static void reset(void) {
    e=(Engine){0}; c=(Counts){0}; in=(Input){.enabled=true,.audio=3};
    tick=0; reject=bad_pin=0;
}
static void plug(void) {
    in.port=(Port){.data=1,.status=0x9680,.dp=0x4000,
                  .power={2,0,5000,500,0x22019032,0x12000000}};
    in.usb=(UsbMatch){.vendor=0x05ac,.product=0x1114,.devices=1,.id=42,.audio=true};
}
static void fresh(void) { reset(); advance(1500); plug(); }
static void game(void) {
    advance(3200);
    assert(in.policy==2 && c.tv_requests==1);
    advance(4350);
    in.port.mode=1; advance(1800);
    assert(e.stage==Playing);
}
static void detach(void) {
    in.port=(Port){0}; in.usb=(UsbMatch){0};
    advance(4500);
}
static void identity(void) {
    reset(); plug(); advance(12000); assert(!c.dp_commands);
    for(int i=0;i<11;i++) {
        fresh();
        switch(i) {
            case 0: in.usb.vendor++; break;
            case 1: in.usb.product++; break;
            case 2: in.usb.devices=2; break;
            case 3: in.usb.rc=1; break;
            case 4: in.policy=2; break;
            case 5: in.port.status|=1; break;
            case 6: in.port.cradle=1; break;
            case 7: in.enabled=false; break;
            case 8: in.port.data=2; break;
            case 9: in.port.status|=0x2000; break;
            case 10: in.policy_rc=1; break;
        }
        advance(10000);
        Counts unrelated=c;
        assert(unrelated.dp_commands==0 && unrelated.tv_requests==0);
    }
    fresh(); advance(1400); in.usb.id++; advance(1300);assert(!c.dp_commands);
    fresh(); bad_pin=1; advance(6000); assert(!c.tv_requests && c.exits==1);
    fresh(); reject=1; advance(12000);assert(c.dp_commands==1 && !c.exits);
    fresh(); reject=2; advance(16000);assert(c.tv_requests==1 && !c.active);
    fresh(); advance(18000);assert(c.tv_requests==1 && c.restores==1 && !c.active);
}
static void glitches(void) {
    fresh(); game();
    in.port.status=0; advance(50); in.port.status=0x9680; advance(2500);
    assert(c.active && !c.restores);
    in.enabled=false; advance(5000); assert(!c.exits && c.restores==1);
    fresh(); game(); observePolicy(&e,1,false); in.enabled=false;
    advance(4000); assert(!c.restores && !c.exits);
    fresh(); game(); tick+=600; in.enabled=false; advance(4000);
    assert(!c.exits && c.restores==1);
    fresh(); game(); in.enabled=false; advance(50); in.audio_rc=2;
    advance(500); in.audio_rc=0; advance(2500); assert(in.audio==TVRoute);
    fresh(); game(); reject=4; detach();
    assert(c.route_changes==3 && in.audio==TVRoute && !e.requested_audio);
    fresh(); game(); in.enabled=false; advance(50); in.audio_rc=1; advance(4500);
    assert(!in.policy && !e.requested_audio && e.stage==WaitReplug);
    for (int i=0;i<4;i++) {
        fresh(); game();
        if (i==0) in.policy=0;
        if (i==1) in.policy=1;
        if (i==2) in.port.cradle=1;
        if (i==3) { in.policy=1; in.port.dp=0; }
        advance(50); in.policy=2; in.port.cradle=0; in.port.dp=0x808a;
        advance(5000); assert(!e.owned && !c.restores && !c.exits);
    }
    fresh(); in.enabled=false; advance(1000);
    in.enabled=true; advance(5000); assert(!c.dp_commands);
    detach(); plug(); game();
}
static void recovery(void) {
    fresh(); advance(3250); tick+=4300; in.port.mode=1; advance(1000);
    assert(c.active && !c.restores); detach(); assert(c.restores==1 && !c.exits);
    fresh(); game(); advance(1800000);
    Counts slow=c;
    assert(slow.active && slow.tv_requests==1 && c.route_changes==1);
    detach(); assert(c.restores==1 && !c.exits && !in.policy);
    plug(); advance(3200); assert(c.tv_requests==2);
    fresh(); game(); in.usb.id++; advance(5000);
    Counts replaced=c; assert(replaced.exits==0 && replaced.restores==1);
    fresh(); game(); in.enabled=false; reject=3; advance(10000);
    assert(c.restores>=2 && c.exits==1 && !in.policy);
    fresh(); game(); in.policy=1; advance(3000); assert(!c.restores);
    fresh(); game(); in.sleeping=true; advance(8000); assert(!c.restores);
    in.sleeping=false; advance(6000); assert(c.restores==1 && !c.exits && c.tv_requests==1);
    fresh(); game(); in.port.dp=0x800a; advance(5000); assert(c.restores==1);
    fresh(); game(); in.policy_rc=5; detach(); assert(!c.restores);
    in.policy_rc=0; advance(6000); assert(c.restores==1);
    fresh();game(); in.port.rc=1;advance(5500);
    assert(c.restores==1 && !in.policy && !c.exits);
    fresh();game(); in.enabled=false;in.port.status|=0x2000;advance(5000);
    assert(c.restores==1 && !c.exits);
    for(int i=1950;i<=3000;i+=50) {
        fresh(); advance(i); detach();
        assert(!in.policy && !c.exits && c.tv_requests==c.restores);
    }
}
static void audio(void) {
    fresh(); in.preference=LeaveSystem; game(); detach(); assert(!c.route_changes);
    fresh(); in.audio=2; game(); in.audio=5; advance(2000);detach();
    Counts headset=c; assert(headset.route_changes==0);
    fresh(); game(); assert(in.audio==4);in.audio=5;detach();assert(in.audio==5);
    fresh(); in.usb.audio=false; game();assert(c.route_changes==0);
    fresh(); in.preference=1; game();assert(in.audio==1);detach();assert(in.audio==3);
}
static void wakeSource(void) {
    fresh();game();in.sleeping=true;advance(2000);in.sleeping=false;in.woke=true;
    in.port.status=0x4680;in.port.allow_input_power=true;
    in.port.power=(PowerState){1,1,15000,3000,0x4b12c,0x3004b12c};
    in.port.dp=0x4000;in.usb.id=144;
}
static void poweredWake(void) {
    wakeSource();in.woke=false;advance(10000);assert(c.tv_requests==1);
    wakeSource();advance(3500);assert(c.tv_requests==2);
    in.port.mode=1;advance(1500);assert(c.active && in.policy==2);
    detach();assert(!in.policy && c.restores==2);
    for (unsigned k=0;k<3;k++) {
        wakeSource();
        for (unsigned j=0;j<80 && e.link.phase!=Armed;j++) advance(50);
        assert(e.link.phase==Armed && e.wake_until);
        if (k==0) in.port.power=(PowerState){1,1,5000,1500,0x36019096,0x10025896};
        if (k==1) tick+=600;
        if (k==2) in.port.status|=8;
        advance(50);
        assert(e.stage==WaitReplug && !e.wake_until);
        plug(); advance(30000);
        assert(c.tv_requests==1 && c.dp_commands==3);
    }
    wakeSource();
    for (unsigned j=0;j<80 && e.stage!=Handshaking;j++) advance(50);
    assert(e.stage==Handshaking && c.dp_commands==4);
    in.port.status|=8;
    assert(!linkCanAct(&e.link,&in.port,ReadCaps,0));
    advance(30000);
    assert(c.tv_requests==1 && c.dp_commands==4 && e.stage==WaitReplug);
    wakeSource();reject=1;advance(45000);
    assert(c.tv_requests==1 && c.dp_commands==4 && !in.policy);
    for (int k=0;k<12;k++) {
        wakeSource();
        switch(k) {
            case 0: in.port.allow_input_power=false;break;
            case 1: in.port.power.power=2;break;
            case 2: in.port.status^=0x800;break;
            case 3: in.usb.product++;break;
            case 4: in.usb.devices=2;break;
            case 5: in.policy=1;break;
            case 6: in.enabled=false;break;
            case 7: in.port.cradle=1;break;
            case 8: in.port.status|=1;break;
            case 9: in.port.power.rdo=0;break;
            case 10: in.port.dp=0x808a;break;
            case 11: in.port.data=2;break;
        }
        advance(25000);
        assert(c.tv_requests==1 && c.dp_commands==3);
    }
    wakeSource();advance(1600);in.usb.id++;advance(30000);assert(c.tv_requests==1);
    wakeSource();advance(1600);in.enabled=false;advance(400);in.enabled=true;
    advance(10000);assert(c.tv_requests==1);
    wakeSource();in.usb.devices=0;advance(25000);in.usb.devices=1;advance(5000);
    assert(c.tv_requests==1);
    wakeSource();in.port.power.current=0;advance(25000);assert(c.tv_requests==1);
    reset();plug();in.sleeping=true;advance(500);in.sleeping=false;
    in.port.power=(PowerState){1,1,15000,3000,0x4b12c,0x3004b12c};
    in.port.status=0x4680;in.port.allow_input_power=true;advance(8000);assert(!c.tv_requests);
}
static void power(void) {
    fresh(); in.power_valid=true;in.battery=50000; game(); in.battery+=1000;
    advance(310000); Trend source=e.trend;
    fresh(); in.port.status=0x4680;in.port.allow_input_power=true;in.port.power=(PowerState){1,1,5000,1500,0x36019096,0x10025896};
    in.power_valid=true;in.battery=50000; in.charging=true; game();
    advance(310000); Trend flat=e.trend;
    in.battery+=500; advance(5000); assert(e.trend.net_gain);
    in.port.power.power=2; advance(50); assert(!e.trend.net_gain);
    in.port.power.power=1; advance(100); in.battery+=500; advance(310000);
    assert(e.trend.net_gain);
    in.power_valid=false; advance(5000); Trend unknown=e.trend;
    assert(!flat.net_gain && !source.net_gain && !unknown.net_gain);
    in.port.power.rdo=0; advance(5000);assert(c.restores==1);
}
static unsigned reads,acks,pauses;
static uint32_t getEvent(unsigned *value) {
    if (!reads++) return 1;
    *value=123;
    return 0;
}
static uint32_t sendAck(unsigned value) {
    assert(value==123);
    return ++acks<3 || reject;
}
static void pauseEvent(unsigned ms) { assert(ms>0); ++pauses; }
static void powerEvents(void) {
    reject=0;
    unsigned v=0;
    assert(!servicePowerRequest(getEvent,sendAck,pauseEvent,&v));
    assert(v==123 && reads==2 && acks==3 && pauses==3);
    reject=1;
    assert(servicePowerRequest(getEvent,sendAck,pauseEvent,&v));
    assert(reads==3 && acks>3 && acks<20);
    assert(actionFresh(250,750) && !actionFresh(250,751));
}
int main(void) {
    Status s={.charging=true,.role=2};
    assert(!reportsCharging(&s));
    s.role=0; assert(!reportsCharging(&s));
    s.role=1; assert(!reportsCharging(&s)); // raw bit can be stale
    s.gain=true; assert(reportsCharging(&s));
    s.power_rc=1; assert(!reportsCharging(&s));
    s.power_rc=0; s.battery_rc=1; assert(!reportsCharging(&s));
    s.battery_rc=0; s.charging=false; assert(!reportsCharging(&s));
    powerEvents();
    identity(); recovery(); audio(); glitches(); power(); poweredWake();
    puts("Passed identity, negotiation, 30 simulated minutes, unplug, ownership, stale samples, PSC retries, sleep, one powered retry, audio and power tests.");
}
