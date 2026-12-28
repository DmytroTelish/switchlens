// SPDX-License-Identifier: GPL-2.0-or-later
// Test the launcher decisions and PM call parameters without launching processes.
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "gate.h"
#define STUDIO_SOUND_ROOT ""

typedef uint64_t u64;
typedef struct { uint64_t program_id; uint8_t storageID; } NcmProgramLocation;
enum { NcmStorageId_None=0 };
#define R_VALUE(value) ((value)&0x3fffffu)

static Status state;
static int enabled, stop, launches, stops, opened, queries;
static bool readable, can_write;
static uint32_t init_rc, lookup_rc, launch_rc;
static uint64_t now;
static unsigned change;

bool readStatus(Status *out) { *out=state; return readable; }
int currentEnabled(void) { return enabled; }
uint64_t nowMs(void) { return now; }
int stopState(void) { return stop; }
bool createStop(void) {
    assert(!stop);
    if (!can_write) return false;
    stops++;
    stop=1;
    return true;
}
uint32_t pmshellInitialize(void) {
    assert(!opened);
    opened=!init_rc;
    return init_rc;
}
void pmshellExit(void) { assert(opened); opened=0; }
uint32_t pmshellGetProcessId(u64 *pid,u64 program) {
    assert(opened && program==UINT64_C(0x4200000000534441));
    queries++;
    if (change==1) state.stage=Restoring;
    if (change==2) stop=1;
    if (change==3) enabled=0;
    if (change==4) now+=7000;
    if (change==5) readable=false;
    if (change==6) state.tick--;
    if (change==10 && queries>=2) return 0x20f;
    if (!lookup_rc) *pid=192;
    return lookup_rc;
}
uint32_t pmshellLaunchProgram(uint32_t flags,const NcmProgramLocation *p,u64 *pid) {
    assert(opened && !flags && p->program_id==UINT64_C(0x4200000000534441));
    assert(!p->storageID && !stop);
    *pid=change==7 ? 0 : 192;
    if (change==8) enabled=0;
    if (change==9) stop=1;
    launches++;
    return launch_rc;
}

static uint64_t launcherPid(void) { return 166; }
#define SOUND_OVERLAY
#include "launcher.c"

static Trial enter(void) {
    assert(!opened);
    readable=can_write=true;
    enabled=1;
    stop=launches=stops=queries=0;
    init_rc=launch_rc=change=0;
    lookup_rc=0x20f;
    now=10000;
    state=(Status){.magic=STUDIO_MAGIC,.tick=9000,.mode=1,.policy=2,.match=1,
        .stream=1,.stage=Playing,.data=1,.protocol=32,.role=1,.dp=0x808a};
    Trial t={.entered=now};
    pollTrial(&t,false,false);
    assert(!t.ready && !launches);
    return t;
}
static Trial readyTrial(void) {
    Trial t=enter();
    now=15100;
    state.tick=15000;
    pollTrial(&t,false,false);
    assert(t.ready && !launches && !queries);
    return t;
}
static void touch(const char *name) {
    FILE *fp=fopen(name,"wb");
    assert(fp && !fclose(fp));
}
static uint64_t launcher;
static bool gameplay;
static bool consume(uint64_t pid,uint64_t now) { return takeTicket(pid,now,&launcher,&gameplay); }
static void overlayControls(void) {
    enter();
    assert(soundPanel(PanelStart).state==PanelWaiting && !launches);
    state.tick=now=11000;
    assert(soundPanel(PanelPoll).state==PanelReady && !launches);
    assert(soundPanel(PanelStart).state==PanelStarting && launches==1);
    assert(consume(192,now) && gameplay);
    lookup_rc=0;
    assert(soundPanel(PanelPoll).state==PanelRunning);
    assert(soundPanel(PanelStart).state==PanelRunning && launches==1);
    readable=false;
    assert(soundPanel(PanelStop).state==PanelStopping && stops==1);
    // The worker can finish before the stop action reaches PM.
    queries=0;change=10;
    assert(soundPanel(PanelStop).state==PanelReset);
    change=0;
    lookup_rc=0x20f;
    assert(soundPanel(PanelStop).state==PanelReset && !opened);
    stop=0;readable=true;
    assert(soundPanel(PanelPoll).state==PanelWaiting);
    state.tick=now=13000;
    assert(soundPanel(PanelStart).state==PanelStarting && consume(192,now));
    lookup_rc=0x1234;
    assert(soundPanel(PanelPoll).state==PanelError && !opened);
    assert(launches==2);
}
int main(void) {
    char dir[]="/tmp/studio-sound-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    overlayControls();
    assert(!issueTicket(192,10000,0,true) && !issueTicket(192,10000,192,true));
    Trial t=enter();
    pollTrial(&t,true,false);
    assert(!launches && !queries);
    state.tick=9100; // Even an advancing tick must have a sample since entry.
    pollTrial(&t,true,false);
    assert(!launches && !queries);
    t=readyTrial();
    pollTrial(&t,true,false);
    assert(launches==1 && !opened && !t.rc);
    assert(!access("activate.bin",F_OK));
    FILE *issued=fopen("activate.bin","rb");
    uint64_t expected[3];
    assert(issued && fread(expected,sizeof(uint64_t),3,issued)==3 && !fclose(issued));
    assert(expected[0]==192 && expected[1]==now && expected[2]==166);
    assert(!consume(191,now) && !consume(192,now-1));
    assert(!consume(192,now+3000));
    assert(consume(192,now+2999) && launcher==166 && !gameplay && !consume(192,now+2999));
    pollTrial(&t,true,false);
    assert(launches==1);

    t=readyTrial();
    t.play=true;
    pollTrial(&t,true,false);
    assert(consume(192,now) && gameplay && launcher==166);
    uint64_t invalid[]={192,now,166,2};
    FILE *bad=fopen("activate.bin","wb");
    assert(bad && fwrite(invalid,1,sizeof invalid,bad)==sizeof invalid && !fclose(bad));
    assert(!consume(192,now));
    pollTrial(&t,false,true);

    for (change=1;change<=6;) {
        unsigned c=change;
        t=readyTrial();
        change=c;
        pollTrial(&t,true,false);
        assert(queries==1 && !launches && !opened);
        change++;
    }
    for (int i=0;i<7;i++) {
        t=readyTrial();
        if (i==0) stop=1;
        if (i==1) stop=-1;
        if (i==2) lookup_rc=0;
        if (i==3) lookup_rc=0x4021;
        if (i==4) init_rc=0x524;
        if (i==5) state.mode=0;
        if (i==6) enabled=-1;
        pollTrial(&t,true,false);
        assert(!launches && !opened && !stops);
        if (i==0) assert(stop==1);
    }
    t=readyTrial();
    launch_rc=0x525;
    pollTrial(&t,true,false);
    assert(launches==1 && !opened && t.rc==launch_rc && !consume(192,now));
    pollTrial(&t,true,false);
    assert(launches==1);
    t=readyTrial();
    pollTrial(&t,true,true);
    assert(!launches && !stops);
    lookup_rc=0;
    readable=false;
    can_write=false;
    pollTrial(&t,false,true);
    assert(!stops && !opened);
    can_write=true;
    pollTrial(&t,true,true);
    assert(!launches && stops==1 && stop==1 && !opened);
    pollTrial(&t,false,true);
    assert(stops==1 && !opened);
    for (unsigned i=7;i<=9;i++) {
        t=readyTrial();
        change=i;
        pollTrial(&t,true,false);
        assert(launches==1 && !opened && access("activate.bin",F_OK)!=0);
    }
    t=readyTrial();
    touch("activate.tmp");
    assert(!consume(192,now));
    pollTrial(&t,true,false);
    assert(!launches && !access("activate.tmp",F_OK));
    touch("activate.bin");
    touch("stop.flag");
    assert(!consume(192,now));
    lookup_rc=0x2001;
    pollTrial(&t,false,true);
    assert(!access("stop.flag",F_OK) && !access("activate.bin",F_OK));
    lookup_rc=0;
    pollTrial(&t,false,true);
    assert(!access("stop.flag",F_OK) && !access("activate.tmp",F_OK));
    lookup_rc=0x20f;
    pollTrial(&t,false,true);
    assert(access("stop.flag",F_OK) && access("activate.bin",F_OK) && access("activate.tmp",F_OK));
    t=readyTrial();
    pollTrial(&t,true,false);
    assert(!access("activate.bin",F_OK));
    touch("stop.flag");
    assert(!consume(192,now));
    pollTrial(&t,false,true);
    assert(!consume(192,now));
    t=readyTrial();
    pollTrial(&t,true,false);
    FILE *fp=fopen("activate.bin","ab");
    assert(fp && fputc(1,fp)==1 && !fclose(fp));
    assert(!consume(192,now));
    pollTrial(&t,false,true);
    assert(!chdir("/") && !rmdir(dir));
    puts("Launcher passed live status, PM errors, single-use process tickets and guarded stop/reset.");
}
