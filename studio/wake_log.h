// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "trace.h"
#define WAKE_PATH STUDIO_DIR "/wake.csv"
#define OLD_WAKE_PATH STUDIO_DIR "/wake-previous.csv"

// Notification producer and main-thread producer use separate queues.
// Only the awake main loop formats output or touches a file.
static TraceQueue power_log,main_log;
static unsigned request_flags;
static Result time_rc=Skipped, wake_rc=Skipped;
static bool trace_error;
static void recordWakeEvent(const char *name,uint32_t rc,unsigned a,unsigned b,unsigned c,unsigned d) {
    tracePush(&main_log,(TraceRow){nowMs(),current_generation,name,rc,a,b,c,d});
}

static void recordSetting(bool force) {
    static unsigned prior=3;
    SetSysSleepSettings cfg={0};
    if (suspended()) return;
    Result rc=setsysGetSleepSettings(&cfg);
    unsigned current=wakeSetting(rc,cfg.flags);
    if (force || current!=prior) recordWakeEvent("ac_wake",rc,current,0,0,0);
    prior=current;
}

static void recordClock(bool resumed) {
    // A steady-clock gap brackets two awake samples. Neither it nor the
    // system tick counter is an OS measurement of time in deep sleep.
    static TimeSteadyClockTimePoint before;
    static bool valid=false;
    static uint64_t prior;
    if (suspended()) return;
    TimeSteadyClockTimePoint point={0};
    Result rc=time_rc?time_rc:timeGetStandardSteadyClockTimePoint(&point);
    uint64_t now=nowMs();
    if (suspended()) return;
    if (resumed) {
        bool same=valid && !rc && !memcmp(&before.source_id,&point.source_id,sizeof(point.source_id));
        uint32_t gap=clockGap(before.time_point,point.time_point,same);
        recordWakeEvent("awake_gap",rc,gap,valid && now-prior<UINT32_MAX?(uint32_t)(now-prior):UINT32_MAX,same,0);
    }
    valid=!rc;
    before=point;
    prior=now;
}

static void recordWakeReason(void) {
    // Read only. Preserve the unclassified low word and result. No wake
    // decision or sleep request is made from a numeric code.
    if (suspended()) return;
    u32 raw=0;
    Result rc=wake_rc;
    if (!rc) rc=serviceDispatchOut(spsmGetServiceSession(),2,raw);
    recordWakeEvent("wake_raw",rc,rc?0:raw,0,0,0);
}

static void recordPort(bool force) {
    static Port previous;
    static UsbMatch usb;
    static unsigned policy=255,policy_rc=Skipped;
    const Port *p=&in.port;
    bool changed=force || previous.mode!=p->mode || previous.cradle!=p->cradle ||
        policy!=in.policy || policy_rc!=in.policy_rc || previous.rc!=p->rc ||
        previous.dp!=p->dp || previous.status!=p->status || previous.data!=p->data ||
        previous.allow_input_power!=p->allow_input_power ||
        memcmp(&previous.power,&p->power,sizeof(p->power)) || usb.id!=in.usb.id ||
        usb.devices!=in.usb.devices || usb.rc!=in.usb.rc;
    if (!changed) return;
    previous=*p;
    usb=in.usb;
    policy=in.policy;
    policy_rc=in.policy_rc;
    recordWakeEvent("readback",in.policy_rc,policy,p->mode,p->cradle,engine.owned);
    recordWakeEvent("port",p->rc,p->status,p->dp,p->data,p->power.power);
    recordWakeEvent("contract",p->rc,p->allow_input_power,p->power.voltage,p->power.current,p->power.charger);
    recordWakeEvent("power_words",p->rc,p->power.pdo,p->power.rdo,p->status,p->dp);
    if (force) recordWakeEvent("wake_pd",p->rc,engine.link.pdo,engine.link.rdo,p->power.pdo,p->power.rdo);
    recordWakeEvent("display",usb.rc,displayMatch(&in),usb.devices,usb.id,usb.interfaces);
}

static void flushTrace(void) {
    if (suspended() || trace_error) return;
    if (atomic_load(&main_log.head)==atomic_load(&main_log.tail) &&
        atomic_load(&power_log.head)==atomic_load(&power_log.tail)) return;
    struct stat s;
    if (!stat(WAKE_PATH,&s) && s.st_size>=262144) {
        if (suspended()) return;
        remove(OLD_WAKE_PATH);
        if (suspended()) return;
        if (rename(WAKE_PATH,OLD_WAKE_PATH)) { trace_error=true; return; }
    }
    if (suspended()) return;
    FILE *f=fopen(WAKE_PATH,"ab");
    if (!f) {trace_error=true; return;}
    if (fseek(f,0,SEEK_END) || (ftell(f)==0 &&
        fputs("ms,generation,event,rc,a,b,c,d\n",f)<0)) trace_error=true;
    // The generation counter identifies the transition. Queues are drained
    // separately, so the reader orders records by generation then tick.
    TraceQueue *queues[]={&power_log,&main_log};
    for (unsigned i=0;i<2 && !suspended() && !trace_error;i++) {
        TraceRow r;
        unsigned lost=traceLost(queues[i]);
        if (lost && fprintf(f,"%llu,%u,dropped,00000000,%u,%u,0,0\n",
             (unsigned long long)nowMs(),current_generation,i,lost)<0) trace_error=true;
        while (!trace_error && !suspended() && tracePop(queues[i],&r)) {
            char line[144];
            if (!traceLine(line,sizeof(line),&r) || fputs(line,f)<0) trace_error=true;
        }
    }
    if (fclose(f)) trace_error=true;
}
