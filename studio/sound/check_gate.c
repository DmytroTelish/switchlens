// SPDX-License-Identifier: GPL-2.0-or-later
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "gate.h"
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include "settings.h"

static uint64_t clockMs(void) { return 1500; }
static const char *issue(void) {
    return soundStatusIssue("stop","status","enabled",clockMs);
}
static void writeSample(const char *path,const void *data,size_t bytes) {
    FILE *fp=fopen(path,"wb");
    assert(fp && fwrite(data,1,bytes,fp)==bytes && !fclose(fp));
}
static void checkReasons(Status s) {
    char dir[]="/tmp/studio-gate-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    SoundSettings cfg;
    assert(readSettings("control.ini",&cfg) && cfg.volume==25 && !cfg.muted && !cfg.boost);
    const char *old="volume=100\nmute=0\n";
    writeSample("control.ini",old,strlen(old));
    assert(readSettings("control.ini",&cfg) && cfg.volume==100 && !cfg.muted && !cfg.boost);
    const char *loud="boost=3\nvolume=100\nmute=0\n";
    writeSample("control.ini",loud,strlen(loud));
    assert(readSettings("control.ini",&cfg) && cfg.volume==100 && !cfg.muted);
    assert(cfg.boost==3);
    const char *bad="boost=4\nvolume=100\nmute=0\n";
    writeSample("control.ini",bad,strlen(bad));
    assert(!readSettings("control.ini",&cfg) && cfg.muted && !cfg.boost);
    assert(!writeSettings("control.ini",(SoundSettings){100,false,4}));
    for (size_t i=0;i<strlen(loud);i++) {
        writeSample("control.ini",loud,i);
        assert(!readSettings("control.ini",&cfg) && cfg.muted);
    }
    for (unsigned b=0;b<=3;b++) for (unsigned n=0;n<=100;n+=5) {
        assert(writeSettings("control.ini",(SoundSettings){n,true,b}));
        assert(readSettings("control.ini",&cfg) && cfg.volume==n && cfg.boost==b && cfg.muted);
        assert(writeSettings("control.ini",(SoundSettings){n,false,b}));
        assert(readSettings("control.ini",&cfg) && cfg.volume==n && cfg.boost==b && !cfg.muted);
    }
    assert(!writeSettings("control.ini",(SoundSettings){101,false,0}));
    const char *junk[]={"","volume=090\n","volume=101\nmute=0\n","volume=000\nmute=2\n",
                        "volume=050\nmute=1\nextra","volume=-01\nmute=0\n"};
    for (int k=0;k<6;k++) {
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
    puts("Sound grant rejected stale, unavailable, inactive and conflicting video states.");
}
