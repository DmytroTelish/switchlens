// SPDX-License-Identifier: GPL-2.0-or-later
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include "monitor_io.h"

static uint64_t clockMs(void) { return 1500; }
static const char *issue(void) {
    return soundStatusIssue("stop","status","enabled",clockMs);
}
static void writeSample(const char *path,const void *data,size_t bytes) {
    FILE *fp=fopen(path,"wb");
    assert(fp && fwrite(data,1,bytes,fp)==bytes && !fclose(fp));
}
static unsigned elapsed;
static Status sample;
static SoundFileStats stats;
static SoundSettings mix;
enum Fault { Persistent, ReplaceStatus, ReplaceMix, Stop, Disable, Disconnect, Stale, Interrupt, Both };
static enum Fault fault;
static uint64_t nowMs(void) { return 7500+elapsed; }
static bool waitMs(unsigned ms) {
    elapsed+=ms;
    assert(ms<=20 && elapsed<=120);
    if (fault==Interrupt) return false;
    if (fault==Stop) writeSample("stop","",0);
    if (fault==Disable) writeSample("enabled","0",1);
    if (elapsed>=60) {
        Status s=sample;
        if (fault==Disconnect) s.match=0;
        if (fault==Stale) s.tick=550; // Fresh at 7500 ms, stale at 7560.
        if (fault==ReplaceStatus || fault==Both || fault==Disconnect || fault==Stale)
            writeSample("status",&s,sizeof s);
        if (fault==ReplaceMix) assert(writeSettings("control.ini",(SoundSettings){100,false}));
    }
    return true;
}
static const char *pollFiles(enum Fault f) {
    elapsed=0;
    fault=f;
    stats=(SoundFileStats){0};
    const SoundFiles files={"stop","status","enabled","control.ini",nowMs,waitMs};
    return pollSoundFiles(&files,&stats,&mix);
}
static void fileRecovery(Status s) {
    sample=s;
    assert(writeSettings("control.ini",(SoundSettings){100,false}));
    assert(!unlink("status"));
    assert(!pollFiles(ReplaceStatus));
    assert(elapsed==60 && stats.statusRecovered==1 && stats.statusErrno==ENOENT);
    assert(!mix.muted && mix.volume==100);

    writeSample("status",&s,sizeof s-1);
    assert(!pollFiles(ReplaceStatus) && elapsed==60);
    assert(stats.statusRecovered==1 && !stats.statusErrno);
    assert(!unlink("status"));
    assert(!strcmp(pollFiles(Persistent),"status_open") && elapsed==120);
    assert(!strcmp(pollFiles(Interrupt),"cancelled") && elapsed==20);
    assert(!strcmp(pollFiles(Stop),"stop_flag") && elapsed==20);
    assert(!unlink("stop"));
    assert(!strcmp(pollFiles(Disable),"disabled") && elapsed==20);
    writeSample("enabled","1",1);
    assert(!strcmp(pollFiles(Disconnect),"display_match") && elapsed==60);
    assert(!strcmp(pollFiles(Persistent),"display_match") && !elapsed);
    // First recovered sample must pass current safety checks.
    assert(!unlink("status"));
    assert(!strcmp(pollFiles(Stale),"status_stale") && elapsed==60);
    writeSample("status",&s,sizeof s);

    writeSample("control.ini","bo",2);
    assert(!pollFiles(ReplaceMix) && elapsed==60);
    assert(!mix.muted && mix.volume==100 && stats.settingsRecovered==1);
    writeSample("control.ini","bo",2);
    assert(!strcmp(pollFiles(Stop),"stop_flag") && elapsed==20);
    assert(!unlink("stop"));
    assert(!unlink("status"));
    assert(!pollFiles(Both) && elapsed==120 && mix.muted);
    assert(stats.statusRecovered==1 && !stats.settingsRecovered && stats.settingsErrors>0);
    assert(!unlink("control.ini"));
    // Losing a previously seen file may not unmute a stream.
    assert(monitorSettings("control.ini",&stats,&mix)==MixMissing && mix.muted);
    assert(stats.settingsErrno==ENOENT);
    assert(!pollFiles(Persistent) && !mix.muted && mix.volume==2);
    const char *bad="boost=9\nvolume=100\nmute=0\n";
    writeSample("control.ini",bad,strlen(bad));
    assert(!pollFiles(Persistent) && mix.muted && !elapsed);
    assert(!unlink("control.ini"));
}

static void checkReasons(Status s) {
    char dir[]="/tmp/studio-gate-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    SoundSettings cfg;
    assert(readSettings("control.ini",&cfg) && cfg.volume==2 && !cfg.muted);
    const char *old="volume=100\nmute=0\n";
    writeSample("control.ini",old,strlen(old));
    assert(readSettings("control.ini",&cfg) && cfg.volume==10 && !cfg.muted);
    const char *loud="boost=3\nvolume=100\nmute=0\n";
    writeSample("control.ini",loud,strlen(loud));
    assert(readSettings("control.ini",&cfg) && cfg.volume==80 && !cfg.muted);
    const char *current="scale=20\nvolume=100\nmute=0\n";
    writeSample("control.ini",current,strlen(current));
    assert(readSettings("control.ini",&cfg) && cfg.volume==100 && !cfg.muted);
    const char *bad="boost=4\nvolume=100\nmute=0\n";
    writeSample("control.ini",bad,strlen(bad));
    assert(!readSettings("control.ini",&cfg) && cfg.muted);
    const char *formats[]={loud,current,old};
    for (size_t j=0;j<3;j++) for (size_t i=0;i<strlen(formats[j]);i++) {
        writeSample("control.ini",formats[j],i);
        assert(!readSettings("control.ini",&cfg) && cfg.muted);
    }
    for (unsigned b=0;b<=3;b++) for (unsigned n=0;n<=100;n+=5) {
        char legacy[40];
        int bytes=snprintf(legacy,sizeof legacy,"boost=%u\nvolume=%03u\nmute=1\n",b,n);
        writeSample("control.ini",legacy,bytes);
        assert(readSettings("control.ini",&cfg) && cfg.muted);
        unsigned oldGain=n*(1u<<b);
        assert(cfg.volume*10<=oldGain && oldGain-cfg.volume*10<10);
    }
    for (unsigned n=0;n<=100;n++) {
        assert(writeSettings("control.ini",(SoundSettings){n,true}));
        assert(readSettings("control.ini",&cfg) && cfg.volume==n && cfg.muted);
        assert(writeSettings("control.ini",(SoundSettings){n,false}));
        assert(readSettings("control.ini",&cfg) && cfg.volume==n && !cfg.muted);
    }
    assert(!writeSettings("control.ini",(SoundSettings){101,false}));
    const char *junk[]={"","volume=090\n","volume=101\nmute=0\n","volume=000\nmute=2\n",
                        "volume=050\nmute=1\nextra","volume=-01\nmute=0\n",
                        "scale=21\nvolume=100\nmute=0\n","scale=20\nvolume=101\nmute=0\n",
                        "scale=20\nvolume=100\nmute=0\nx","volume=091\nmute=0\n"};
    for (size_t k=0;k<sizeof junk/sizeof junk[0];k++) {
        writeSample("control.ini",junk[k],strlen(junk[k]));
        assert(!readSettings("control.ini",&cfg) && cfg.muted);
    }
    assert(!unlink("control.ini"));
    assert(!strcmp(issue(),"status_open"));
    writeSample("status",&s,sizeof s-1);
    assert(!strcmp(issue(),"status_short"));
    writeSample("status",&s,sizeof s);
    assert(!strcmp(issue(),"enable_read"));
    writeSample("enabled","0",1);
    assert(!strcmp(issue(),"disabled"));
    writeSample("enabled","1",1);
    assert(!issue());
    fileRecovery(s);
    FILE *extra=fopen("status","ab");
    assert(extra && fputc(0,extra)==0 && !fclose(extra));
    const char *reason=issue();
    assert(reason && !strcmp(reason,"status_extra"));
    assert(!strcmp(soundIssue(&s,8000,1),"status_stale"));
    assert(!strcmp(soundIssue(&s,999,1),"status_future"));
    s.stage=Restoring;
    writeSample("status",&s,sizeof s);
    assert(!strcmp(issue(),"tv_state"));
    writeSample("stop","",0);
    assert(!strcmp(issue(),"stop_flag"));
    assert(!unlink("stop") && !unlink("status") && !unlink("enabled"));
    assert(!chdir("/") && !rmdir(dir));
}
int main(void) {
    assert(!stopOnPower(0,0));
    for (unsigned n=1;n<=7;n++) assert(stopOnPower(0,n));
    assert(stopOnPower(1,0));
    Status s={.magic=STUDIO_MAGIC,.tick=1000,.mode=1,.policy=2,.match=1,.stream=1,
        .stage=Playing,.data=1,.protocol=32,.role=1,.dp=0x808a};
    assert(soundLive(&s,7999,1));
    checkReasons(s);
    s.dp=0x818a; s.role=2;
    assert(soundLive(&s,1000,1));
    assert(!soundLive(&s,8000,1) && !soundLive(&s,999,1));
    assert(!soundLive(&s,1500,0) && !soundLive(&s,1500,-1));
    uint32_t *invalid[]={&s.magic,&s.stage,&s.data,&s.mode,&s.policy,&s.protocol,&s.role,
        &s.dp,&s.match,&s.stream,&s.init_rc,&s.usb_rc,&s.power_rc,&s.policy_rc};
    for (unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++) {
        uint32_t old=*invalid[i];
        *invalid[i]=0xffffffff;
        assert(!soundLive(&s,1001,1));
        *invalid[i]=old;
    }
    puts("Sound status and settings recovery, retry limits, cancellation and grant checks passed.");
}
