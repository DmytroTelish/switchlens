// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine.h"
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
static void recovery(void) {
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
    fresh(); in.audio=2; game(); in.audio=5; advance(2000);detach();
    Counts headset=c; assert(headset.route_changes==0);
    fresh(); game(); assert(in.audio==4);in.audio=5;detach();assert(in.audio==5);
    fresh(); in.usb.audio=false; game();assert(c.route_changes==0);
    fresh(); in.preference=1; game();assert(in.audio==1);detach();assert(in.audio==3);
}
static void power(void) {
    fresh(); in.power_valid=true;in.battery=50000; game(); in.battery+=1000;
    advance(310000); Trend source=e.trend;
    fresh(); in.port.status=0x4680;in.port.allow_input_power=true;in.port.power=(PowerState){1,1,5000,1500,0x36019096,0x10025896};
    in.power_valid=true;in.battery=50000; in.charging=true; game();
    advance(310000); Trend flat=e.trend;
    in.battery+=500; advance(5000); assert(e.trend.net_gain);
    in.power_valid=false; advance(5000); Trend unknown=e.trend;
    assert(!flat.net_gain && !source.net_gain && !unknown.net_gain);
    in.port.power.rdo=0; advance(5000);assert(c.restores==1);
}
int main(void) {
    identity(); recovery(); audio(); power();
    puts("Passed identity, negotiation, 30 simulated minutes, unplug, restoration, sleep, audio and power tests.");
}
