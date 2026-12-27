// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include "lab.h"
#include "sound.h"

static Lab lab;
static Sample s;
static uint64_t now;
static unsigned enter, tv, back, exits, error;
static bool stopped,quitting;
static uint64_t onAt,offAt;

uint32_t linkPerform(LinkAction a,uint8_t b[5],uint8_t pin) {
    assert(commandAllowed(a,true,stopped,quitting));
    assert(mayWrite(&lab,&s,now));
    assert(linkCanAct(&lab.link,&s.in.port,a,pin));
    if (a==Enter) enter++;
    if (a==ReadCaps || a==ConfirmCaps) memcpy(b,(uint8_t[]){4,0x45,0,error==1?8:0x14,0},5);
    if (a==Configure && error!=2) s.in.port.dp=0x808a;
    if (a==ExitDP) { s.in.port.dp=0x4000; exits++; }
    return 0;
}
uint32_t setLabPolicy(unsigned value) {
    if (value==2) {
        assert(mayWrite(&lab,&s,now) && lab.link.pin==4 && lab.link.ready_seen);
        if (error==6) return Skipped;
        tv++; onAt=now;
        if (error==4) return 48;
    } else {
        assert(!value && lab.owned && s.in.policy==2 && !s.in.port.cradle);
        back++; offAt=now;
        if (error==3 && back==1) return 49;
        s.in.port.mode=0;
    }
    s.in.policy=value;
    return 0;
}
static void reset(void) {
    stopped=quitting=false;
    now=10000;
    lab=(Lab){0}; s=(Sample){0};
    enter=tv=back=exits=error=0;
    s.in.port=(Port){.data=1,.status=0x4e80,.dp=0x4000,.allow_input_power=true,
        .power={1,1,5000,500,0x36019032,0x1000c832}};
    s.in.usb=(UsbMatch){.vendor=AppleVendor,.product=StudioProduct,.devices=1,.id=88};
    s.in.enabled=true;
    s.owner=(Status){.magic=LegacyMagic,.stage=WaitReplug,.role=1,.data=1,.match=1,.status=0x4e80};
    strcpy(s.owner.message,"Replug after wake");
}
static void tick(bool a,bool stop) {
    s.owner.tick=now;
    stepLab(&lab,&s,now,a,stop);
    now+=50;
}
static void run(int ms) { for (int i=0;i<ms;i+=50) tick(false,false); }
static void begin(void) { run(3200); tick(true,false); run(1300); }
static void play(void) { begin(); assert(tv==1);run(4300);s.in.port.mode=1;tick(false,false); }
static void refusals(void) {
    for (int i=0;i<23;i++) {
        reset();
        switch(i) {
            case 0:s.in.port.power.power=2;break;
            case 1:s.in.port.power.charger=0;break;
            case 2:s.in.port.power.pdo=0;break;
            case 3:s.in.port.power.rdo=0;break;
            case 4:s.in.port.status|=8;break;
            case 5:s.in.port.status|=1;break;
            case 6:s.in.port.status|=0x2000;break;
            case 7:s.in.port.status|=0x1000;break;
            case 8:s.in.usb.devices=2;break;
            case 9:s.in.usb.product++;break;
            case 10:s.owner.stage=Playing;break;
            case 11:s.owner.message[0]=0;break;
            case 12:s.in.policy=2;break;
            case 13:s.in.port.cradle=1;break;
            case 14:s.in.port.mode=1;break;
            case 15:s.in.port.power.rdo=0x10025896;break;
            case 16:s.in.policy_rc=1;break;
            case 17:s.in.port.data=2;break;
            case 18:s.owner.magic=0;break;
            case 19:s.in.enabled=false;break;
            case 20:s.in.port.dp=0x808a;break;
            case 21:s.in.port.power.current=0;break;
            case 22:s.owner.magic=0x53570103u;break;
        }
        begin();assert(!enter && !tv);
    }
    reset();run(6000);assert(!enter);
    s.in.port.power.current=450;tick(true,false);assert(!enter);
    reset();run(3100);s.in.usb.id++;tick(true,false);assert(!enter);
    reset();run(3100);now+=700;tick(true,false);assert(!enter);
    reset();run(3100);s.owner.tick=now-8100;stepLab(&lab,&s,now,true,false);assert(!enter);
    reset();run(3100);tick(true,true);assert(!enter);
}
static void heartbeat(void) {
    assert(!commandAllowed(Enter,true,true,false));
    assert(!commandAllowed(ExitDP,false,false,false));
    assert(!commandAllowed(Configure,true,false,true));
    reset();s.owner.tick=now;
    for(int i=0;i<65;i++,now+=50) stepLab(&lab,&s,now,i==60,false);
    assert(!enter && lab.link.phase!=Armed);
    reset();run(3200);s.owner.tick=now-500;stepLab(&lab,&s,now,true,false);assert(!enter);
    reset();s.in.port.power.current=5000;begin();assert(!enter);
    reset();s.in.port.power.rdo=0x1000c8ff;begin();assert(!enter);
}
static void interruptTests(void) {
    reset();play(); now+=1000;run(2000);assert(back==1 && !exits);
    reset();begin();now+=1000;s.in.port.mode=1;run(2000);assert(back==1 && !exits);
    reset();error=6;begin();run(2000);assert(!tv && exits==1);
    reset();play();s.in.policy_rc=1;s.in.policy=1;tick(false,false);
    s.in.policy_rc=0;s.in.policy=2;tick(false,true);run(1500);
    assert(!back && !exits);
    reset();error=3;play();tick(false,true);s.in.policy=0;s.in.port.mode=0;
    run(1000);assert(back==1 && !exits);
    for (int i=0;i<2;i++) {
        reset();run(3100);tick(true,false);stopped=!i;quitting=i;tick(false,true);run(1000);
        assert(enter==1 && !tv && exits==1);
        reset();play();stopped=!i;quitting=i;tick(false,true);run(2000);assert(back==1 && exits==1);
    }
}
static void busySample(bool busy,bool cancel) {
    Port *p=&s.in.port;
    p->status=busy?0x6e80:0x4e80;
    p->allow_input_power=false;
    p->power=(PowerState){1,1,5000,500,0x0004b12c,0x3004b12c};
    uint32_t offers[7]={0x2f01912c,0x0002d12c,0x0004b12c,0x000641d6};
    Supply ps={.count=4,.mv=15000,.ma=3000,.role=1,.type=1,.input=1200,.enough=true};
    if (readOffers(p)) qualifyInput(p,&ps,offers);
    if (busy) {
        assert(!linkCanAct(&lab.link,p,ExitDP,0));
        assert(!linkCanAct(&lab.link,p,Configure,4));
    }
    tick(false,cancel);
}
static void busyContract(void) {
    reset();busySample(false,false);run(3000);tick(true,false);assert(enter==1);
    busySample(true,false);assert(lab.state==LabLink && lab.link.phase==Entering);
    busySample(false,false);assert(lab.link.phase==Configuring);
    busySample(true,false);assert(lab.state==LabLink && lab.link.phase==Configuring);
    busySample(false,false);
    busySample(true,true);assert(!exits && lab.link.phase==Stopping);
    busySample(true,true);assert(!exits && lab.state==LabLink);
    busySample(false,true);assert(exits==1 && !tv);
    reset();for (int i=0;i<60;i++) busySample(true,false);
    tick(true,false);assert(!enter);
}
static void matchedInput(void) {
    for (unsigned i=0;i<=12;i++) {
        reset();
        Input *in=&s.in;
        in->port.power=(PowerState){1,1,5000,500,0x0004b12c,0x3004b12c};
        uint32_t offers[7]={0x2f01912c,0x0002d12c,0x0004b12c,0x000641d6};
        Supply ps={.count=4,.mv=15000,.ma=3000,.role=1,.type=1,.input=1200,.enough=true};
        switch (i) {
            case 1:ps.count=2;break;
            case 2:ps.role=2;break;
            case 3:ps.type=0;break;
            case 4:ps.mv=5000;break;
            case 5:ps.ma=500;break;
            case 6:offers[2]++;break;
            case 7:in->port.power.rdo=0x2004b12c;break;
            case 8:in->port.power.rdo=0x3004b12d;break;
            case 9:ps.input=0;break;
            case 10:ps.enough=false;break;
            case 11:in->port.power.voltage=9000;break;
            case 12:in->port.power.current=1800;break;
        }
        bool valid=qualifyInput(&in->port,&ps,offers);
        if (i) { assert(!valid);begin();assert(!enter); }
        else {
            assert(valid && in->port.power.voltage==15000 && in->port.power.current==3000);
            play();run(31000);assert(tv==1 && back==1 && exits==1);
        }
    }
}
static void monitorTests(void) {
    reset();begin();
    for (int i=0;i<110;i++,now+=40) monitorSample(&lab,&s.in,now,true);
    s.in.port.mode=1;tick(false,false);
    assert(lab.state==LabView && !lab.link.interrupted);
    now+=700;monitorSample(&lab,&s.in,now,true);
    assert(lab.link.interrupted);
    reset();begin();s.in.usb.id++;monitorSample(&lab,&s.in,now,true);
    assert(lab.link.interrupted);
}
static void bounded(void) {
    reset();play();run(29500);assert(!back);run(1200);
    assert(back==1 && offAt-onAt>=30000 && offAt-onAt<38000 && exits==1);
    assert(lab.state==LabDone && !lab.owned);
    begin();assert(enter==1);
    for (error=1;error<=2;error++) {
        unsigned k=error; reset(); error=k; begin();run(6000);assert(!tv && exits==1);
    }
    reset();error=3;play();tick(false,true);run(2000);assert(back==2 && !s.in.policy);
    reset();error=4;begin();run(1800);assert(tv==1 && !back);
    reset();begin();run(16000);assert(back==1);
    reset();play();s.in.policy=1;tick(false,false);s.in.policy=2;run(1000);assert(!back && !exits);
    reset();play();s.in.port.cradle=1;run(1800);assert(!back && !exits);
    reset();play();s.in.port.power.power=2;run(1800);assert(back==1 && !exits);
    reset();play();s.in.usb.id++;run(1800);assert(back==1 && !exits);
    reset();play();s.in.port.dp=0x800a;run(1800);assert(back==1);
    reset();play();s.in.policy_rc=2;tick(false,true);run(12000);
    assert(lab.state==LabDone && !back && !exits && strstr(lab.reason,"unconfirmed"));
    reset();play();s.in.policy_rc=2;tick(false,true);run(1500);assert(!back);
    s.in.policy_rc=0;run(1200);assert(back==1 && !exits);
}
static void audio(void) {
    assert(outData(1,1,192) && !outData(0x81,1,192) && !outData(1,0x11,4));
    assert(!outData(0,1,32) && !outData(2,2,256));
    int16_t buf[ToneFrames*2];
    makeTone(buf);
    int peaks[2]={0};
    for(int i=0;i<ToneFrames;i++) for(int j=0;j<2;j++) {
        int v=buf[2*i+j]; if (v<0) v=-v;
        assert(v<=1600);
        if (v>peaks[j]) peaks[j]=v;
        if(i<ToneFrames/2) { if(j) assert(!v); } else if(!j) assert(!v);
    }
    assert(peaks[0]>1000 && peaks[1]>1000 && !buf[0] && !buf[ToneFrames*2-1]);
}
int main(void) {
    busyContract(); matchedInput(); refusals(); bounded(); audio(); heartbeat(); interruptTests(); monitorTests();
    puts("Lab passed wake gate, 23 denials, hotplug, timer, ownership, recovery, endpoints and stereo pulses.");
}
