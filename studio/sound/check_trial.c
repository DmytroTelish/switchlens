// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include "capture.h"
#include "pcm.h"
#include "../../probes/studio-formats/speaker.h"
static PcmQueue q;
static uint64_t now;
static int fault;
static unsigned claims,stops,releases,packets,pumps,starts;
static bool live(void) { return fault!=1; }
static bool foreground(void) { return fault!=6 || now<15; }
static uint64_t labNow(void) { return now; }
uint32_t captureStart(void) { ++starts;return fault==2; }
uint32_t captureStop(void) { stops++;return fault==5; }
uint32_t capturePump(uint64_t wait,CaptureConsumer feed,void *ctx) {
    now+=wait/1000000;
    ++pumps;
    if (fault==3 || (fault==7 && !wait)) return 1;
    int16_t data[2048]={0};
    if (fault!=4) data[3]=2048;
    if (wait) feed(data,1024,ctx);
    return 0;
}
static bool action(Step s);
static bool streamPackets(unsigned count,unsigned (*next)(uint8_t *,unsigned,unsigned)) {
    uint8_t buf[288];
    assert(count==30000 && q.available>=1536);
    for (unsigned i=0;i<5;i++) {
        if (next(buf,fault==8?96000:48000,i)!=288) return false;
        packets++;
    }
    return true;
}
#include "application.h"
static bool waitForApplication(void) {
    if (fault<9) return true;
    ApplicationWait w={.launcher=166,.worker=192};
    for (now=0;now<=AppWaitMs;now+=200) {
        unsigned pid=(fault==10 || now<55000) ? 166 : now<60000 ? 0 : 210;
        AppState result=sampleApplication(&w,now,pid?0:AppAbsent,pid);
        if (result!=WaitingApp) return result==HaveApp;
    }
    assert(0);
    return false;
}
#include "trial.h"
static bool action(Step s) {
    if (s==Claim) claims++;
    if (s==Release) releases++;
    return s!=Send || deliver();
}
int main(void) {
    ApplicationWait w={.launcher=166,.worker=192};
    assert(sampleApplication(&w,0,0,166)==WaitingApp);
    assert(sampleApplication(&w,200,0,192)==WaitingApp);
    assert(sampleApplication(&w,400,0,210)==WaitingApp);
    assert(sampleApplication(&w,1000,0,211)==WaitingApp);
    assert(sampleApplication(&w,2200,0,211)==WaitingApp);
    assert(sampleApplication(&w,2799,0,211)==WaitingApp);
    assert(sampleApplication(&w,2800,0,211)==HaveApp);
    assert(sampleApplication(&w,3000,0,211)==HaveApp);
    ApplicationWait selected=w;
    assert(sampleApplication(&w,3200,0,212)==EndApp);
    assert(!strcmp(w.issue,"app_changed"));
    assert(sampleApplication(&w,3400,0,211)==EndApp);
    w=selected;assert(sampleApplication(&w,3200,AppAbsent,0)==EndApp);
    assert(!strcmp(w.issue,"app_gone"));
    w=selected;assert(sampleApplication(&w,4001,0,211)==EndApp);
    assert(!strcmp(w.issue,"app_poll_gap"));
    w=(ApplicationWait){.launcher=166,.worker=192};
    assert(sampleApplication(&w,0,1,211)==EndApp);
    assert(!strcmp(w.issue,"app_query"));
    w=(ApplicationWait){.launcher=166,.worker=192};
    assert(sampleApplication(&w,AppWaitMs,0,166)==EndApp);
    assert(!strcmp(w.issue,"app_timeout"));
    // Returning to HOME and starting a game later can take longer than
    // the original 45 s. The menu already produces nonzero samples.
    fault=9;
    assert(trySound() && starts==1 && now>=60000);
    assert(capture_started && capture_tick==60600 && !signal_timeout);
    fault=10;
    starts=claims=0;
    assert(!trySound() && !starts && !claims && now==90000);
    for (fault=0;fault<9;fault++) {
        q=(PcmQueue){0}; now=claims=stops=releases=packets=pumps=0;
        bool ok=trySound();
        assert(ok==(fault==0));
        assert(stops==(unsigned)(fault!=1 && fault!=2));
        assert(claims==releases && claims==(unsigned)(fault==0 || fault==5 || fault>=7));
        assert(capture_started==(fault!=1 && fault!=2));
        assert(signal_timeout==(fault==4));
        if (fault==4) assert(now==45000);
        if (!fault) assert(packets==5 && pumps>=7);
        if (fault==7 || fault==8) assert(!packets);
    }
    puts("Audible feed required, 45s silence timeout, 48kHz only and capture teardown passed.");
}
