// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include <stdarg.h>
#include "capture.h"
#include "pcm.h"
#include "../../probes/studio-formats/speaker.h"
static PcmQueue q;
static uint64_t now;
static int fault;
static unsigned claims,stops,releases,packets,pumps,starts;
static char logRows[32][128];
static unsigned rows;
static void recordLab(const char *fmt,...) {
    assert(rows<32);
    va_list args;
    va_start(args,fmt);
    int n=vsnprintf(logRows[rows],sizeof logRows[rows],fmt,args);
    va_end(args);
    assert(n>0 && n<128);
    rows++;
}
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
static bool streamPackets(unsigned count,unsigned (*next)(uint8_t *,unsigned,unsigned),bool (*drain)(void)) {
    uint8_t buf[288];
    assert(count==30000 && q.available>=1536 && drain && !drain());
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

// Run the same callback used by USB. A nonzero capture peak and no
// underruns can still mean every game packet was digital silence.
static int read24(const uint8_t *p) {
    int v=p[0]+256*p[1]+65536*p[2];
    return v>=8388608 ? v-16777216 : v;
}
static void outputTrial(void) {
    fault=0;
    q=(PcmQueue){0};
    rows=0;
    memset(levels,0,sizeof levels);
    int16_t input[96]={0};
    int16_t lead[3072]={7905};
    pcmFeed(lead,1536,&q);
    uint8_t buf[288];
    bool left=false,right=false;
    for (unsigned ms=0;ms<30000;ms++) {
        // 32 ms queue delay. Start with silence after the transient. Then
        // feed known values, including the previous run's peak and extremes.
        for (int i=0;i<48;i++) {
            input[2*i]=ms<1968?0:ms<2968?1024:ms<3968?7905:INT16_MIN;
            input[2*i+1]=ms<1968?0:ms<2968?-512:ms<3968?-7905:INT16_MAX;
        }
        pcmFeed(input,48,&q);
        assert(nextGamePacket(buf,48000,ms)==288);
        assert(q.available==1536 && !q.dropped && !q.silence);
        for (int i=0;i<48;i++) {
            int l=read24(buf+6*i),r=read24(buf+6*i+3);
            assert(l>=-166000 && l<=166000 && r>=-166000 && r<=166000);
            if (ms<600 || ms>=29400) {
                unsigned at=ms<600?ms:ms-29400;
                if (at<300) { assert(!r); if (l>165000) left=true; }
                else { assert(!l); if (r>165000) right=true; }
                if (at==599 && i==47) { assert(left && right);left=right=false; }
            } else if (ms<2000) assert(!l && !r);
            else if (ms<3000) assert(l==32768 && r==-16384);
            else if (ms<4000) assert(l>165900 && r==-l);
            else if (ms<29398) assert(l< -165900 && r>165900);
            else if (ms==29399 && i==47) assert(!l && !r);
        }
    }
    assert(!rows && !nextGamePacket(buf,48000,30000));
    reportLevels();
    assert(rows==32);
    assert(strstr(logRows[0],"out=opening ms=0 packets=600 nonzero=440"));
    assert(strstr(logRows[1],"out=game ms=600 packets=400 nonzero=0 peak=0,0"));
    assert(strstr(logRows[2],"out=game ms=1000 packets=1000 nonzero=0 peak=0,0"));
    assert(strstr(logRows[3],"nonzero=1000 peak=32768,16384 rms=32768,16384"));
    assert(strstr(logRows[30],"out=game ms=29000 packets=400 nonzero=400"));
    assert(strstr(logRows[31],"out=closing ms=29400 packets=600 nonzero=440"));
    assert(!strcmp(strstr(logRows[0],"peak="),strstr(logRows[31],"peak=")));
}
static void liveVolume(void) {
    q=(PcmQueue){0};
    int16_t input[3072];
    for (int i=0;i<3072;i+=2) { input[i]=INT16_MAX;input[i+1]=INT16_MIN; }
    pcmFeed(input,1536,&q);
    playMode=true;
    setMix((SoundSettings){100,false});
    resetOutput();
    uint8_t buf[288];
    unsigned last=0;
    for (unsigned ms=0;ms<3000;ms++) {
        if (ms==2100) setVolume(80);
        if (ms==2150) setMix((SoundSettings){100,true});
        if (ms==2200) setVolume(0);
        if (ms==2250) setVolume(101);
        if (ms==2300) setVolume(10);
        pcmFeed(input,48,&q);
        assert(nextGamePacket(buf,48000,ms)==288);
        int l=read24(buf),r=read24(buf+3);
        assert(l>=0 && l<=6640000 && r<=0 && r>=-6640000);
        if (ms>4 && ms<2100) assert((unsigned)l>=last && (unsigned)l-last<=3400);
        if (ms>=1950 && ms<2100) assert(l>6639000 && r< -6639000);
        if (ms>=2100 && ms<2150) assert(l>5311000 && l<=5312000);
        if (ms>=2150 && ms<2300) assert(!l && !r);
        if (ms>=2300 && ms<2500) assert(l>0 && (unsigned)l-last<=3400);
        if (ms>=2500) assert(l>663900 && l<=664000);
        last=(unsigned)l;
    }
    assert(fullMs==151 && mutedMs==150);
    assert(q.available==1536 && !q.silence);
    unsigned offsets[]={29400,30000,180000,3600000,43199997};
    for (unsigned i=0;i<5;i++) {
        pcmFeed(input,48,&q);
        assert(nextGamePacket(buf,48000,offsets[i])==288);
        assert(read24(buf)>663900 && read24(buf+3)<-663900);
    }
    assert(nextGamePacket(buf,48000,43199999)==288);
    assert(!read24(buf+282) && !read24(buf+285));
    assert(!nextGamePacket(buf,48000,43200000));
    assert(!levels[0].packets && !levels[31].packets);
    assert(levels[1].packets==1000 && levels[1].nonzero==1000 && levels[3].nonzero==850);
}
// The diagnostic must retain its original, quieter maximum.
static void diagnosticMaximum(void) {
    int16_t input[3072];
    for (int i=0;i<3072;i+=2) { input[i]=8091;input[i+1]=-8091; }
    q=(PcmQueue){0};
    pcmFeed(input,1536,&q);
    uint8_t buf[288];
    playMode=false;
    setMix((SoundSettings){100,false});
    resetOutput();
    for (unsigned ms=0;ms<2600;ms++) {
        pcmFeed(input,48,&q);
        assert(nextGamePacket(buf,48000,ms)==288);
        int v=read24(buf);
        if (ms<600) assert(v>=-166000 && v<=166000);
        else assert(v>=0 && v<=664000);
    }
}
// The selected game maximum is ten times the unboosted 0.2.2 output.
// Use a quiet stereo pair to avoid engaging the limiter.
static void singleSlider(void) {
    playMode=true;
    setVolume(100);
    resetOutput();
    uint8_t packet[288]={0};
    for (unsigned ms=0;ms<2100;ms++) {
        // 1000 and -500 in signed 24-bit, little endian.
        packet[0]=0xe8; packet[1]=3; packet[2]=0;
        packet[3]=12; packet[4]=254; packet[5]=255;
        applyVolume(packet,false);
    }
    assert(read24(packet)==40000 && read24(packet+3)==-20000);
    for (int v=100;v>=0;v--) {
        setVolume((unsigned)v);
        packet[0]=0xe8; packet[1]=3; packet[2]=0;
        applyVolume(packet,false);
        assert(read24(packet)==400*v);
    }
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
        rows=0;
        q=(PcmQueue){0}; now=claims=stops=releases=packets=pumps=0;
        bool ok=trySound();
        assert(ok==(fault==0));
        assert(stops==(unsigned)(fault!=1 && fault!=2));
        assert(claims==releases && claims==(unsigned)(fault==0 || fault==5 || fault>=7));
        assert(capture_started==(fault!=1 && fault!=2));
        assert(signal_timeout==(fault==4));
        if (fault==4) assert(now==45000);
        if (!fault) {
            assert(packets==5 && pumps>=7);
            // The first five milliseconds of the reference are zero.
            // The log must describe those bytes, even with a nonzero input.
            assert(q.peak==2048 && rows==1);
            assert(strstr(logRows[0],"packets=5 nonzero=0 peak=0,0 rms=0,0"));
        }
        if (fault==7 || fault==8) assert(!packets);
    }
    outputTrial();
    liveVolume();
    diagnosticMaximum();
    singleSlider();
    puts("Audible feed required, silence timeout, 48kHz, teardown and 30s reference trial passed.");
}
