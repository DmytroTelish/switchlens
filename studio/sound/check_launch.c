// SPDX-License-Identifier: GPL-2.0-or-later
// Test the launcher decisions and PM call parameters without launching processes.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "gate.h"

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
    if (!lookup_rc) *pid=192;
    return lookup_rc;
}
uint32_t pmshellLaunchProgram(uint32_t flags,const NcmProgramLocation *p,u64 *pid) {
    assert(opened && !flags && p->program_id==UINT64_C(0x4200000000534441));
    assert(!p->storageID && !stop);
    *pid=192;
    launches++;
    return launch_rc;
}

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
int main(void) {
    Trial t=enter();
    pollTrial(&t,true,false);
    assert(!launches && !queries);
    state.tick=9100; // Even an advancing tick must have a sample since entry.
    pollTrial(&t,true,false);
    assert(!launches && !queries);
    t=readyTrial();
    pollTrial(&t,true,false);
    assert(launches==1 && !opened && !t.rc);
    pollTrial(&t,true,false);
    assert(launches==1);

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
    assert(launches==1 && !opened && t.rc==launch_rc);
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
    puts("Launcher passed explicit consent, fresh status, PM errors, one launch and stop checks.");
}
