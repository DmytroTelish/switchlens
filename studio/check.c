// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine.h"
#include "power.h"
#include "startup.h"
#include "shared.h"
#include "contract.h"
#include <assert.h>

typedef struct { unsigned dp_commands,tv_requests,restores,exits,route_changes,link_calls,refreshes; bool active; } Counts;
static Counts c;
static Engine e;
static Input in;
static uint64_t tick;
static unsigned reject, bad_pin;
static bool checkReplug;
static bool secondSample(LinkAction a, uint8_t pin);
uint32_t linkPerform(LinkAction a,uint8_t b[5],uint8_t pin) {
    if (checkReplug && !secondSample(a,pin)) return Skipped;
    ++c.link_calls;
    assert(linkCanAct(&e.link,&in.port,a,pin));
    assert(displayMatch(&in));
    if (a==Enter || a==SetPins || a==Configure || a==ExitDP) c.dp_commands++;
    if (a==Enter && reject==1) return Skipped;
    if (a==ReadCaps || a==ConfirmCaps) memcpy(b,(uint8_t[]){4,0x45,0,bad_pin?8:0x14,0},5);
    if (a==Configure) in.port.dp=reject==5?0x800a:reject==8?0xffff:0x808a;
    if (a==ExitDP) { c.exits++; in.port.dp=0x4000; }
    return 0;
}
static bool refreshSample(uint8_t value);
uint32_t studioPolicy(uint8_t value) {
    if (e.refresh!=NoRefresh) {
        if (!refreshSample(value)) return Skipped;
        if (value==2) ++c.refreshes;
    }
    if (value==2) {
        c.tv_requests++;
        if (reject==2) return 42;
    } else {
        assert(value==0);
        c.restores++;
        if (reject==3 && c.restores==1) return 41;
        if (reject==6) return 0; // Auto call returned, TV policy persists
        if (reject!=7) in.port.mode=0;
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
    checkReplug=false;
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
static void connectedBoot(void) {
    for (int powered=0;powered<=1;powered++) {
        reset(); plug(); in.preference=LeaveSystem;
        if (powered) {
            tick=24600;
            in.port.status=0x4e80; in.port.allow_input_power=true;
            in.port.power=(PowerState){1,1,15000,3000,0x4b12c,0x3004b12c};
        }
        advance(2000);
        assert(!c.link_calls && !c.tv_requests);
        advance(1200);
        assert(c.tv_requests==1 && c.dp_commands==3 && !c.refreshes);
        in.port.mode=1; advance(5000);
        assert(c.active && e.owned && c.tv_requests==1 && !c.route_changes);
        detach(); assert(!in.policy && !e.owned && c.restores==1 && !c.exits);
    }
    // Services and the USB identity can arrive at different times.
    reset(); tick=9000; plug(); in.usb.devices=0;
    advance(2600); in.usb.devices=1; in.policy_rc=1;
    advance(2600); in.policy_rc=0; advance(1950); in.usb.id++;
    advance(1900); assert(!c.link_calls); advance(1400);
    assert(c.tv_requests==1 && c.dp_commands==3);

    for (int k=0;k<16;k++) {
        reset(); plug(); tick=20000;
        switch(k) {
            case 0: in.usb.vendor++; break;
            case 1: in.usb.product++; break;
            case 2: in.usb.devices=2; break;
            case 3: in.usb.rc=1; break;
            case 4: in.port.mode=1; break;
            case 5: in.policy=2; break;
            case 6: in.port.cradle=1; break;
            case 7: in.port.status|=1; break;
            case 8: in.port.status|=0x2000; break;
            case 9: in.port.data=2; break;
            case 10: in.port.dp=0x808a; break;
            case 11: in.port.power.power=1; break;
            case 12: in.port.rc=1; break;
            case 13: in.enabled=false; advance(1000); in.enabled=true; break;
            case 14: in.port.status|=0x10; break;
            case 15: in.port.status|=8; break;
        }
        advance(18000);
        assert(!c.link_calls && !c.tv_requests && !c.restores && !c.refreshes);
    }
    reset(); plug(); reject=1; advance(15000); reject=0; advance(12000);
    assert(c.dp_commands==1 && !c.tv_requests && !c.refreshes);
    detach(); plug(); game();
    // A busy boot can delay a sample. Count only fresh observations.
    reset(); plug(); advance(1650); tick+=900; advance(1900);
    assert(!c.link_calls); advance(1600); assert(c.tv_requests==1);
    reset(); plug(); advance(2050); tick+=501; advance(50);
    assert(!c.link_calls);
    reset(); plug(); advance(1200); in.sleeping=true; advance(3500);
    in.sleeping=false; in.woke=true; advance(7000); assert(!c.link_calls);
    // All bits set used to pass the HPD mask and trigger a TV request.
    reset(); plug(); reject=8; advance(5000);
    assert(!c.tv_requests && !c.restores && !e.owned && e.stage==WaitReplug);
    reset(); plug(); advance(3200); in.port.mode=1; advance(500);
    assert(c.active); in.port.dp=0xffff; advance(2000);
    assert(!c.active && c.restores==1 && !e.owned);
    for (unsigned ms=200;ms<=2050;ms+=1850) {
        reset(); plug(); advance(ms);
        assert(!discoveryAwake(&e,true,tick)); // actual sleep
        assert(discoveryAwake(&e,false,tick));
        advance(2000); assert(!c.link_calls);
        advance(100); assert(e.stage==Handshaking && !discoveryAwake(&e,false,tick));
        advance(1250); assert(c.tv_requests==1);
    }
    reset(); plug(); in.enabled=false; advance(500);
    assert(discoveryAwake(&e,false,tick));
    in.enabled=true; advance(5500); assert(!c.link_calls);
}
// 0.2.9 saw 45A0 at boot, 0020 immediately before sleep, then a
// powered display on the opposite orientation after two power cycles.
// Only a fresh, clean host on a normal wake may start discovery here.
static void emptyToPoweredWake(void) {
    for (int k=0;k<26;k++) {
        reset(); in.preference=LeaveSystem; tick=10610;
        in.port=(Port){.status=0x45a0,.dp=0x4000};
        advance(24900);
        tick=35548;
        in.port=(Port){.status=k==1 ? 0 : 0x0020};
        if (k==2) in.enabled=false;
        if (k==3) in.port.rc=1;
        if (k==4) in.usb.devices=1;
        if (k==5) in.policy=1;
        if (k==6) in.port.status|=1;
        if (k==7) in.port.data=2;
        if (k==8) in.port.dp=0x4000;
        if (k==9) in.usb.rc=1;
        if (k==10) in.port.power.power=1;
        advance(750);
        tick=40134;in.sleeping=true;in.woke=true;
        step(&e,&in,tick);
        if (k!=1) { tick=69247;step(&e,&in,tick); }
        assert(!c.link_calls && !c.tv_requests);
        tick=71801;in.sleeping=false;in.normal_wake=k!=11;
        in.enabled=true;in.policy=0;plug();
        in.usb.id=13;in.usb.interfaces=8;in.usb.protocol=32;
        in.port.status=k==1?0x4680:0x4e80;
        in.port.allow_input_power=true;
        in.port.power=(PowerState){1,1,15000,3000,0x4b12c,0x3004b12c};
        if (k==12) in.woke=false;
        if (k==13) in.port.allow_input_power=false;
        if (k==14) in.usb.product++;
        if (k==15) in.port.status|=0x20;
        if (k==16) in.port.mode=1;
        if (k==17) in.policy=2;
        if (k==18) in.port.cradle=1;
        if (k==19) in.enabled=false;
        if (k==20) in.port.power.current=0;
        advance(50); in.woke=false; advance(1350);
        if (k==21) in.port.status^=0x800;
        if (k==22) in.usb.id++;
        if (k==23) tick+=501;
        if (k==24) in.port.power.rdo++;
        if (k==25) in.port.allow_input_power=false;
        advance(550);
        assert(!c.link_calls && !c.tv_requests);
        advance(1700);
        if (k<2) {
            assert(c.tv_requests==1 && c.dp_commands==3);
            in.port.mode=1;
            advance(21000);
            assert(c.active && c.tv_requests==1 && !c.restores && !c.exits);
        } else {
            advance(21000);
            assert(!c.link_calls && !c.tv_requests);
        }
    }
}

// Replay 0.2.10. The first wake still saw an empty port. The next
// sleep began 945 ms after returning to discovery, before the old
// unplug debounce and poll interval could both complete.
static void quickWake(void) {
    reset(); in.preference=LeaveSystem;
    for (tick=10477;tick<33107;tick+=250) step(&e,&in,tick);
    in.sleeping=in.woke=true;
    step(&e,&in,46835);
    in.sleeping=false; in.normal_wake=true;
    step(&e,&in,49399);
    in.woke=false;
    for (tick=49539;tick<50484;tick+=250) step(&e,&in,tick);
    assert(!c.link_calls && !c.tv_requests);
    in.sleeping=in.woke=true;
    step(&e,&in,73564);
    in.sleeping=false;
    tick=76089; plug();
    in.port.status=0x9e80;
    in.usb.id=4; in.usb.interfaces=8; in.usb.protocol=32;
}
static void quickEmptyWake(void) {
    for (int k=0;k<4;k++) {
        quickWake();
        if (k==1) {
            in.port.status=0x4e80; in.port.allow_input_power=true;
            in.port.power=(PowerState){1,1,15000,3000,0x4b12c,0x3004b12c};
        }
        if (k==2) in.port.status=0x9680;
        if (k==3) in.usb=(UsbMatch){0};
        advance(50); in.woke=false;
        if (k==3) {
            advance(1450); assert(!c.link_calls);
            plug(); in.port.status=0x9e80;
        }
        advance(1950); assert(!c.link_calls);
        advance(1500);
        assert(c.tv_requests==1 && c.dp_commands==3 && in.policy==2);
        in.port.mode=1; advance(25000);
        assert(c.active && c.tv_requests==1 && !c.route_changes);
        detach(); assert(!in.policy && c.restores==1);
    }

    for (int k=0;k<25;k++) {
        quickWake();
        switch (k) {
            case 0: in.normal_wake=false;break;
            case 1: in.woke=false;break;
            case 2: in.enabled=false;break;
            case 3: in.port.status|=0x20;break;
            case 4: in.port.status|=0x2000;break;
            case 5: in.port.power.pdo++;break;
            case 6: in.port.power.rdo++;break;
            case 7: in.port.power.current=0;break;
            case 8: in.port.power.power=1;break;
            case 9: in.port.data=2;break;
            case 10: in.usb.devices=2;break;
            case 11: in.usb.product++;break;
            case 12: in.port.dp=0x808a;break;
            case 13: in.policy=2;break;
            case 14: in.port.cradle=1;break;
            case 15: in.usb.rc=1;break;
            case 16: in.usb=(UsbMatch){0};break;
        }
        advance(50); in.woke=false; advance(1450);
        switch (k) {
            case 16: advance(21000);break;
            case 17: in.port.status^=0x800;break;
            case 18: in.usb.id++;break;
            case 19: tick+=501;break;
            case 20: in.port.power.rdo++;break;
            case 21: in.port.power.voltage=15000;break;
            case 22: in.usb.devices=0;break;
            case 23: in.enabled=false;break;
            case 24: in.sleeping=true;break;
        }
        advance(100);
        in.sleeping=false; in.enabled=true; in.policy=0;
        plug(); in.port.status=0x9e80;
        advance(25000);
        assert(!c.link_calls && !c.tv_requests);
    }
    quickWake(); reject=1; advance(4000); reject=0;
    assert(c.dp_commands==1 && !c.tv_requests);
    in.sleeping=true; advance(50); in.sleeping=false; advance(25000);
    assert(c.dp_commands==1 && !c.tv_requests);
}

// Boot cable in the device role. Require new host identity after normal wake.
static void bootPowerRecovery(void) {
    for (int k=0;k<20;k++) {
        reset();
        in.preference=LeaveSystem;
        in.port=(Port){.status=0x4da0,.dp=0x4000};
        if (k==1) in.port.status=0x4580;
        if (k==2) in.enabled=false;
        if (k==3) in.port.rc=1;
        if (k==4) in.port.cradle=1;
        if (k==5) in.port.status|=0x2000;
        if (k==6) in.port.dp=0x808a;
        if (k==7) in.policy=1;
        advance(20000);
        assert(!c.link_calls && !c.tv_requests);
        // The main loop sees the transition only after the OS is awake.
        tick+=18000;
        in.sleeping=true;
        advance(4500);
        in.sleeping=false; in.woke=true; in.enabled=true; in.policy=0;
        in.normal_wake=k!=19;
        plug();
        in.port.status=k==1?0x4680:0x4e80;
        in.port.allow_input_power=true;
        in.port.power=(PowerState){1,1,15000,3000,0x4b12c,0x3004b12c};
        if (k==8) in.port.allow_input_power=false;
        if (k==9) in.usb.product++;
        if (k==10) in.port.status^=0x800;
        if (k==11) in.woke=false;
        if (k==12) in.port.status|=0x20;
        if (k==13) in.port.power.current=0;
        if (k==14) in.enabled=false;
        if (k==15) in.port.cradle=1;
        if (k==16) in.usb.devices=0;
        advance(50); in.woke=false; advance(1200);
        if (k==17) in.usb.id++;
        if (k==18) tick+=501;
        assert(!c.link_calls);
        advance(2400);
        if (k<2) { in.port.mode=1; advance(800); assert(c.active); }
        advance(22000);
        if (k<2) {
            assert(c.tv_requests==1 && c.link_calls==6);
        } else {
            assert(!c.tv_requests && !c.link_calls);
        }
    }
}
static void livePowerChange(void) {
    for (int k=0;k<11;k++) {
        fresh(); in.preference=LeaveSystem; game();
        unsigned calls=c.link_calls;
        in.port.status=0x4680;
        in.port.allow_input_power=true;
        in.port.power=(PowerState){1,1,15000,3000,0x4b12c,0x3004b12c};
        if (k==1) in.port.allow_input_power=false;
        if (k==2) in.usb.id++;
        if (k==3) in.port.status^=0x800;
        if (k==4) in.port.dp=0x4000;
        if (k==5) in.port.status|=0x2000;
        if (k==6) in.port.cradle=1;
        if (k==7) in.port.power.current=0;
        if (k==8) in.port.status|=0x20;
        if (k==9) in.port.rc=1;
        if (k==10) tick+=501;
        advance(200);
        assert(e.link.initial_role==2);
        advance(6500);
        if (!k) {
            assert(c.active && e.link.initial_role==1 && e.owned);
            assert(c.link_calls==calls && !c.restores && c.tv_requests==1);
            detach();
            assert(!e.owned && c.restores==1 && !c.exits);
        } else assert(!c.active && !c.exits && e.link.initial_role==2);
    }
}
static void identity(void) {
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
    for (unsigned k=0;k<4;k++) {
        wakeSource();
        for (unsigned j=0;j<80 && e.link.phase!=Armed;j++) advance(50);
        assert(e.link.phase==Armed && e.wake_until);
        if (k==0) in.port.power=(PowerState){1,1,5000,1500,0x36019096,0x10025896};
        if (k==1) tick+=600;
        if (k==2) in.port.status|=8;
        if (k==3) in.port.status|=0x10;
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
// Replay the 0.2.2 trace. DP falls to insert-only but OMM still reports
// our TV policy and TV mode after the charger role changes.
static void resumeSession(void) {
    fresh(); in.preference=LeaveSystem; in.port.status=0x9e80; game();
    in.port.dp=0x818a;
    in.sleeping=true; advance(30000);
    assert(c.restores==0 && c.dp_commands==3 && c.tv_requests==1);
    in.sleeping=false; in.woke=true;
    in.port.status=0x4e80; in.port.allow_input_power=true;
    in.port.power=(PowerState){1,1,15000,3000,0x4b12c,0x3004b12c};
    in.port.dp=0x4000; in.usb.id=144;
}
static void directWake(void) {
    resumeSession();
    advance(50); in.woke=false;
    assert(in.policy==2 && in.port.mode==1 && c.restores==0);
    advance(1800);
    assert(c.dp_commands==3 && !c.active && e.owned);
    advance(1600);
    assert(c.active && e.owned && c.tv_requests==1 && !c.restores);
    assert(c.dp_commands==6 && e.usb_id==144 && e.played<1500);
    in.sleeping=true; advance(60000);
    assert(!c.restores && c.dp_commands==6 && !c.route_changes);
    in.sleeping=false;in.woke=true;in.port.dp=0x4000;in.usb.id++;
    advance(50);in.woke=false;advance(5000);
    assert(c.active && c.dp_commands==9 && c.tv_requests==1 && !c.restores);
    detach();
    assert(c.restores==1 && !c.exits && !in.policy && !c.route_changes);
    // When the OS already returned to handheld, use the original one-shot path.
    resumeSession();in.policy=in.port.mode=0;advance(3500);
    assert(c.tv_requests==2 && !c.restores);in.port.mode=1;advance(100);
    assert(c.active);detach();assert(c.restores==1);
    for (int k=0;k<13;k++) {
        resumeSession();advance(2000);in.woke=false;
        switch(k) {
            case 0: in.usb.id++;break;
            case 1: in.port.power.rdo++;break;
            case 2: in.port.status^=0x800;break;
            case 3: in.enabled=false;break;
            case 4: tick+=501;break;
            case 5: in.port.allow_input_power=false;break;
            case 6: in.port.status|=8;break;
            case 7: in.usb.devices=2;break;
            case 8: in.port.mode=0;break;
            case 9: in.port.power.current=0;break;
            case 10: in.usb.rc=1;break;
            case 11: in.port.rc=1;break;
            case 12: in.sleeping=true;advance(500);assert(!c.restores);
                     in.sleeping=false;in.woke=true;break;
        }
        advance(24000);
        assert(!e.owned && !in.policy && c.restores==1 && !c.exits);
        assert(c.tv_requests==1 && c.dp_commands==3 && !c.route_changes);
    }
    for (int k=0;k<6;k++) {
        resumeSession();
        if(k==0) reject=1;             // command blocked
        if(k==1) bad_pin=1;
        if(k==2) reject=5;             // missing HPD
        if(k==3) {advance(2150);in.usb.id++;}
        if(k==4) {advance(2150);in.port.power.pdo++;}
        if(k==5) {advance(2150);reject=3;in.enabled=false;}
        advance(15000);
        assert(!e.owned && !in.policy && c.tv_requests==1 && !c.exits);
        assert(c.restores==(k==5?2u:1u) && c.dp_commands==(k==2?6u:4u));
    }
    for (int k=0;k<3;k++) {
        resumeSession();advance(1400);
        if(k==0) in.port.cradle=1;
        if(k==1) in.policy=1;
        if(k==2) observePolicy(&e,0,false);
        advance(10000);
        assert(!e.owned && !c.restores && c.dp_commands==3);
    }
    resumeSession();advance(2200);detach();
    assert(!in.policy && c.restores==1 && c.tv_requests==1 && !c.exits);
}
// The second 0.2.4 wake retained TV and HPD but both screens stayed dark.
static unsigned readyWake(void) {
    resumeSession(); in.usb.id=27;
    advance(50); in.woke=false; advance(6000);
    assert(c.active && c.tv_requests==1 && !c.restores && c.dp_commands==6 && !c.refreshes);
    unsigned calls=c.link_calls;
    in.sleeping=true; advance(38900);
    assert(!c.restores && c.link_calls==calls && !c.route_changes);
    in.sleeping=false; in.woke=true; in.usb.id=34;
    assert(in.port.dp==0x808a && in.port.status==0x4e80);
    return calls;
}
static void retainedSignal(void) {
    unsigned calls=readyWake();
    advance(50); in.woke=false;
    assert(in.policy==2 && !c.restores && e.owned && !c.active);
    assert(e.usb_id==34 && !e.wake_until && !resumeValid(&e,&in,tick));
    advance(200); assert(!c.active && !c.refreshes);
    advance(50);
    // 0.2.7 got a fresh rejection after tearing down a good powered
    // session. Keep the link untouched through Auto, handheld and TV.
    assert(!c.active && !c.refreshes && c.link_calls==calls && c.restores==1);
    assert(!in.policy && !in.port.mode && !e.owned && in.port.dp==0x808a);
    tick+=565; // Observed synchronous Auto call duration.
    advance(250); assert(c.tv_requests==1 && !c.active);
    advance(50); assert(c.tv_requests==2 && in.policy==2 && !c.active);
    tick+=4341; // Observed synchronous TV call duration.
    in.port.mode=1; advance(5000);
    assert(c.active && e.owned && !e.trend.net_gain && !e.link.attempted);
    assert(!e.link.retain_tv && c.link_calls==calls && !c.exits);
    in.sleeping=true; advance(5000);
    in.sleeping=false; in.woke=true; in.port.dp=0x818a; in.usb.id++;
    advance(50); in.woke=false; advance(600); in.port.mode=1; advance(6000);
    assert(c.active && e.usb_id==35 && c.restores==2 && c.tv_requests==3);
    assert(c.refreshes==2 && c.link_calls==calls);
    detach();
    assert(c.link_calls==calls && c.restores==3 && !in.policy && !c.route_changes);
    plug(); advance(3200); in.port.mode=1; advance(1800);
    assert(c.active && c.tv_requests==4);

    for (int k=0;k<21;k++) {
        calls=readyWake();
        if (k<16) { advance(150); in.woke=false; }
        switch(k) {
            case 0: in.usb.id++; break;
            case 1: in.port.dp=0x800a; break;
            case 2: in.port.dp=0x4000; break;
            case 3: in.port.power.pdo++; break;
            case 4: in.port.power.rdo++; break;
            case 5: in.port.allow_input_power=false; break;
            case 6: in.port.power.power=2; break;
            case 7: in.port.status^=0x800; break;
            case 8: in.enabled=false; break;
            case 9: tick+=501; break;
            case 10: in.usb.rc=1; break;
            case 11: in.usb.devices=2; break;
            case 12: in.port.mode=0; break;
            case 13: in.sleeping=true; advance(500); assert(!c.restores);
                     in.sleeping=false; in.woke=true; break;
            case 14: in.port.cradle=1; break;
            case 15: in.policy=1; break;
            case 16: in.port.status|=0x2000; break;
            case 17: in.port.status|=0x10; break;
            case 18: in.port.dp=0xffff; break;
            case 19: in.port.power.rdo++; break;
            case 20: in.woke=false; break;
        }
        advance(25000);
        assert(!e.owned && !c.active && c.tv_requests==1 && !c.route_changes);
        assert(!c.refreshes && c.link_calls==calls && c.restores==(k==14 || k==15 ? 0u:1u));
    }
    calls=readyWake(); advance(400); in.enabled=false; advance(5000);
    assert(!c.active && c.restores==1 && c.link_calls==calls);
    readyWake(); advance(100); detach();
    assert(!e.owned && c.restores==1 && !c.exits);
    // A later wake can still require a fresh negotiation.
    readyWake(); advance(650); in.port.mode=1; advance(5000); assert(c.active && c.refreshes==1);
    in.sleeping=true; advance(5000);
    in.sleeping=false; in.woke=true; in.port.dp=0x4000; in.usb.id++;
    advance(50); in.woke=false; advance(5000);
    assert(c.active && c.dp_commands==9 && c.restores==1 && c.tv_requests==2 && c.refreshes==1);
    // An enabled signal alone cannot bridge a source-to-sink role change.
    resumeSession(); in.port.dp=0x808a;
    advance(50); in.woke=false; advance(25000);
    assert(!c.active && !e.owned && c.restores==1 && c.dp_commands==3);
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
static unsigned starts[BootReady],problem,pause_after,until,waits;
static bool blocked;
static uint32_t openPart(BootPart p) {
    assert(!blocked && p<BootReady);
    ++starts[p];
    if (p==pause_after) blocked=true;
    return p==problem && starts[p]<=until ? 99 : 0;
}
static void pauseBoot(unsigned ms) { assert(ms>0); ++waits; }
static bool paused(void) { return blocked; }
static void startupTests(void) {
    for (unsigned i=0;i<=BootReady;++i) {
        BootState state={0};
        memset(starts,0,sizeof(starts)); problem=i; until=2; waits=0;
        pause_after=BootReady; blocked=false;
        uint32_t rc=startServices(&state,openPart,paused,pauseBoot);
        if (i==BootListener) {
            assert(rc==99 && starts[i]==1 && !starts[BootMode] && !waits);
            continue;
        }
        assert(!rc && state.next==BootReady);
        assert(waits==(i<BootClock?2u:0u));
        for (unsigned k=0;k<BootReady;++k)
            assert(starts[k]==(k==i && i<BootClock ? 3u : 1u));
    }
    for (unsigned i=BootListener;i<BootReady;++i) {
        BootState state={0};
        memset(starts,0,sizeof(starts)); problem=BootReady; waits=0;
        pause_after=i; blocked=false;
        assert(!startServices(&state,openPart,paused,pauseBoot));
        assert(blocked && state.next==i+1 && !waits);
        blocked=false;
        assert(!startServices(&state,openPart,paused,pauseBoot));
        for (unsigned k=0;k<BootReady;++k) assert(starts[k]==1);
    }
    BootState s={0};
    pause_after=BootReady; problem=BootUsbHost; until=1000; waits=0;
    memset(starts,0,sizeof(starts));
    assert(startServices(&s,openPart,paused,pauseBoot)==99);
    assert(s.next==BootUsbHost && !starts[BootChip] && waits>0 && waits<1000);
    s=(BootState){0}; problem=BootBattery; waits=0;
    memset(starts,0,sizeof(starts));
    assert(!startServices(&s,openPart,paused,pauseBoot));
    assert(s.next==BootReady && waits>0 && waits<1000);
}
static void powerEvents(void) {
    // A second PSC cycle completes during the first settle delay. Its
    // ReadySleep bit may already have been consumed by the first iteration.
    atomic_bool requested=true;
    bool pending=false;
    collectWake(&pending,&requested);
    assert(pending && !atomic_load(&requested));
    atomic_store(&requested,true);
    collectWake(&pending,&requested);
    collectWake(&pending,&requested);
    assert(pending && !atomic_load(&requested));
    pending=false;
    collectWake(&pending,&requested);
    assert(!pending);
    reject=0;
    unsigned v=0;
    assert(!servicePowerRequest(getEvent,sendAck,pauseEvent,&v));
    assert(v==123 && reads==2 && acks==3 && pauses==3);
    reject=1;
    assert(servicePowerRequest(getEvent,sendAck,pauseEvent,&v));
    assert(reads==3 && acks>3 && acks<20);
    assert(actionFresh(250,750) && !actionFresh(250,751));
}
// The actual platform preflight, with the second hardware sample supplied
// independently of the state machine's previous sample.
static Input observed;
static bool quiet;
static uint64_t nowMs(void) { return tick; }
static bool suspended(void) { return quiet; }
static uint32_t mode(Port *p,uint8_t *policy) {
    if (observed.policy_rc) return observed.policy_rc;
    *policy=observed.policy;
    observePolicy(&e,*policy,false);
    p->mode=observed.port.mode;p->cradle=observed.port.cradle;
    observePolicy(&e,*policy,p->cradle);
    return 0;
}
static uint32_t portState(Port *p) {
    uint32_t m=p->mode,c0=p->cradle;
    *p=observed.port;p->mode=m;p->cradle=c0;
    return observed.port.rc;
}
static UsbMatch identify(void) { return observed.usb; }
#define engine e
#define fresh sampleFresh
#include "preflight.h"
#undef fresh
#undef engine
static bool secondSample(LinkAction a, uint8_t pin) {
    observed=in;
    if (reject==40 && a==ReadBefore) observed.port.status=0x9e80;
    if (reject==41 && a==Enter) observed.port.status=0x9ec0;
    if (reject==42 && a==Enter) observed.usb.id++;
    if (reject==43 && a==Enter) observed.port.power.rdo++;
    if (reject==44 && a==Enter) observed.policy=2;
    if (reject==45 && a==ReadCaps) observed.port.status|=0x20;
    if (reject==46 && a==Enter) tick+=501;
    Port p;
    return sampleFresh(&p) && linkCanAct(&e.link,&p,a,pin);
}

static void emptyWithResult(void) {
    in.port=(Port){.status=0x20}; in.usb=(UsbMatch){0};
    advance(1550);
}
static void matchedSource(void) {
    plug(); in.port.status=0x9ea0;
    checkReplug=true;
}
static void replugTests(void) {
    // Observed 0.2.6 sequence. Supply a plausible 5 V contract and
    // simulated acknowledgements, neither recorded by the old service.
    reset(); in.preference=LeaveSystem; tick=10401;
    in.port=(Port){.status=0x4da0,.dp=0x4000}; advance(22700);
    in.sleeping=true; advance(6500); in.sleeping=false; in.woke=true;
    advance(50); in.woke=false; advance(5300);
    in.port.status=0x0da0; advance(100);
    assert(e.stage==WaitReplug && !c.link_calls);
    emptyWithResult();
    in.port=(Port){.status=0x1aa0,.dp=0x4000}; advance(250);
    in.port.status=0x9ea0; advance(250);
    matchedSource(); in.usb.devices=0; advance(1350);
    in.usb.devices=1; in.usb.id=4; advance(2000); assert(!c.link_calls);
    advance(100); assert(c.link_calls==2 && c.dp_commands==1 && !c.tv_requests);
    in.port.status=0x9e80; advance(1200);
    assert(c.link_calls==6 && c.tv_requests==1 && !c.refreshes);
    in.port.mode=1; advance(1000); assert(c.active);
    detach(); assert(c.restores==1);

    // Neither an attached boot nor a short or unverified detach qualifies.
    reset(); matchedSource(); advance(10000); assert(!c.link_calls);
    reset(); in.port.status=0x20; advance(750); matchedSource(); advance(5000);
    assert(!c.link_calls);
    reset(); in.port.status=0x10; advance(1550); matchedSource(); advance(5000);
    assert(!c.link_calls);
    for (unsigned k=0;k<18;k++) {
        reset(); emptyWithResult(); matchedSource(); advance(1950);
        Input prior=in;
        switch (k) {
            case 0: in.enabled=false; break;
            case 1: in.port.status=0x9e80; break;
            case 2: in.port.status=0x9ea8; break;
            case 3: in.port.status|=1; break;
            case 4: in.port.status|=0x2000; break;
            case 5: in.port.rc=1; break;
            case 6: in.port.cradle=1; break;
            case 7: in.port.mode=1; break;
            case 8: in.policy=2; break;
            case 9: in.usb.id++; break;
            case 10: in.usb.devices=0; break;
            case 11: in.usb.devices=2; break;
            case 12: in.usb.rc=1; break;
            case 13: in.port.power.power=1; break;
            case 14: in.port.dp=0x808a; break;
            case 15: tick+=501; break;
            case 16: in.sleeping=true; break;
            case 17: in.port.status^=0x800; break;
        }
        advance(50); in=prior; advance(5000);
        assert(!c.link_calls && !c.tv_requests);
    }
    for (unsigned k=40;k<=46;k++) {
        reset(); emptyWithResult(); matchedSource(); reject=k;
        advance(2100); in.port.status=0x9e80; advance(6000);
        assert(c.tv_requests==0 && e.stage==WaitReplug);
        if (k!=45) assert(!c.dp_commands);
    }
    // The old result is never an acknowledgement of our own Enter.
    reset(); emptyWithResult(); matchedSource(); advance(10000);
    assert(c.link_calls==2 && !c.tv_requests && !c.exits && e.stage==WaitReplug);
    emptyWithResult(); matchedSource(); in.port.status^=0x800; advance(2100);
    assert(c.link_calls==4); in.port.status=0x9680; advance(1200);
    assert(c.tv_requests==1);
}
// Use the actual independent preflight on both refresh policy calls.
static bool refreshSample(uint8_t value) {
    observed=in;
    switch (reject) {
        case 20: observed.usb.id++; break;
        case 21: observed.port.power.rdo++; break;
        case 22: observed.port.status^=0x800; break;
        case 23: observed.policy=value; break;
        case 24: observed.port.mode=value==2; break;
        case 25: observed.port.cradle=1; break;
        case 26: observed.port.allow_input_power=false; break;
        case 27: observed.port.status|=0x2000; break;
        case 28: observed.port.status|=0x10; break;
        case 29: observed.port.dp=0x800a; break;
        case 30: observed.port.dp=0xffff; break;
        case 31: observed.usb.devices=2; break;
        case 32: observed.usb.rc=1; break;
        case 33: observed.port.rc=1; break;
        case 34: observed.policy_rc=1; break;
        case 35: tick+=501; break;
        case 36: quiet=true; break;
    }
    bool ok=freshRefresh(value);
    quiet=false;
    return ok;
}

static void refreshFailures(void) {
    for (unsigned leg=0;leg<2;leg++) for (unsigned k=20;k<=36;k++) {
        unsigned calls=readyWake();
        if (leg) { advance(400); in.woke=false; assert(c.restores==1 && !e.owned); }
        reject=k; advance(15000);
        assert(!c.active && !e.owned && !c.refreshes && c.link_calls==calls);
        assert(c.tv_requests==1 && !c.exits && !c.route_changes);
        assert(c.restores==(!leg && (k==23 || k==25) ? 0u:1u));
    }
    for (int k=0;k<22;k++) {
        unsigned calls=readyWake();
        if (k==0) reject=6;
        if (k==1) reject=7;
        advance(400); in.woke=false;
        assert(c.restores==1 && !c.active && !e.owned);
        switch (k) {
            case 0: break;
            case 1: break;
            case 2: in.port.dp=0x800a; break;
            case 3: in.port.status|=0x2000; break;
            case 4: in.usb.id++; break;
            case 5: in.port.power.rdo++; break;
            case 6: in.port.power.pdo++; break;
            case 7: in.port.status^=0x800; break;
            case 8: in.port.status|=0x60; break;
            case 9: in.enabled=false; break;
            case 10: tick+=501; break;
            case 11: in.sleeping=true; advance(500); assert(c.restores==1);
                     in.sleeping=false; in.woke=true; break;
            case 12: in.port.cradle=1; break;
            case 13: in.policy=1; break;
            case 14: in.port.allow_input_power=false; break;
            case 15: in.port=(Port){0}; in.usb=(UsbMatch){0}; break;
            case 16: in.port.dp=0x4000; break;
            case 17: in.port.dp=0xffff; break;
            case 18: in.port.power.current=0; break;
            case 19: in.policy=2; break;
            case 20: in.port.mode=1; break;
            case 21: in.port.rc=41; break;
        }
        advance(25000);
        assert(!e.owned && !c.active && !c.exits && !c.route_changes);
        assert(c.link_calls==calls && !c.refreshes && c.tv_requests==1 && c.restores==1);
    }
    unsigned calls=readyWake(); reject=7; advance(1100); // delayed handheld
    assert(!c.active && c.tv_requests==1 && !in.policy && in.port.mode);
    in.port.mode=0; advance(250); assert(c.tv_requests==1);
    advance(50); assert(c.tv_requests==2 && c.refreshes==1);
    advance(15000); // TV never confirmed, restore Auto once
    assert(!c.active && !e.owned && c.restores==2 && c.link_calls==calls);
    calls=readyWake(); reject=3; advance(20000); // first Auto call failed
    assert(!c.active && !e.owned && !c.refreshes && c.restores==2 && c.link_calls==calls);
    calls=readyWake(); reject=2; advance(20000); // TV request failed
    assert(!c.active && !e.owned && c.refreshes==1 && c.restores==1 && c.link_calls==calls);
    calls=readyWake(); advance(300); tick+=5001; advance(20000);
    assert(!c.active && !e.owned && !c.refreshes && c.link_calls==calls);
    // Changes after TV request but before readback still invalidate the test.
    for (unsigned k=0;k<5;k++) {
        calls=readyWake(); advance(600);
        assert(c.refreshes==1 && !c.active);
        in.port.mode=1;
        if (k==0) in.port.status|=0x60;
        if (k==1) in.usb.id++;
        if (k==2) in.port.power.rdo++;
        if (k==3) in.port.cradle=1;
        if (k==4) in.port.allow_input_power=false;
        advance(15000);
        assert(!c.active && !e.owned && !c.exits && c.link_calls==calls && c.refreshes==1);
        assert(c.restores==(k==3?1u:2u));
    }
}
static void adapter(void) {
    Port p={0};
    resumeSession();advance(2050);
    observed=in;
    assert(sampleFresh(&p));
    assert(!freshRefresh(0) && !freshRefresh(2));
    assert(linkCanAct(&e.link,&p,ReadBefore,0));
    observed.port.status|=0x10;
    assert(!sampleFresh(&p));
    for (int i=0;i<12;i++) {
        resumeSession(); advance(2050);
        observed=in; quiet=false;
        switch(i) {
            case 0:observed.policy=0;break;
            case 1:observed.port.mode=0;break;
            case 2:observed.usb.id++;break;
            case 3:observed.port.power.rdo++;break;
            case 4:observed.port.cradle=1;break;
            case 5:observed.port.status^=0x800;break;
            case 6:observed.port.allow_input_power=false;break;
            case 7:observed.port.rc=1;break;
            case 8:observed.policy_rc=1;break;
            case 9:quiet=true;break;
            case 10:observed.port.power.current=0;break;
            case 11:tick+=501;break;
        }
        assert(!sampleFresh(&p));
    }
    quiet=false;fresh();advance(2050);observed=in;assert(sampleFresh(&p));
    observed.port.mode=1;observed.policy=2;assert(!sampleFresh(&p));
    reset(); plug(); advance(3000);
    assert(e.stage==SwitchingTV && e.link.ready_seen);
    observed=in; observed.policy=0;
    assert(freshTV());
    observed.port.dp=0x818a; assert(freshTV());
    observed.port.dp=0xffff; assert(!freshTV());
    observed.port.dp=0x8080; assert(!freshTV());
    observed.port.dp=0x808a; observed.usb.id++; assert(!freshTV());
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
    startupTests(); powerEvents(); replugTests();
    connectedBoot(); emptyToPoweredWake(); quickEmptyWake(); bootPowerRecovery(); livePowerChange(); identity(); recovery(); audio(); glitches(); power(); poweredWake(); directWake(); retainedSignal(); refreshFailures(); adapter();
    puts("Passed startup, replug replay, attached boot, identity, negotiation, 30 simulated minutes, unplug, ownership, stale samples, PSC retries, sleep, powered retry, one-shot video refresh, audio and power tests.");
}
