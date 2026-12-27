// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// USB status must stay observable when the applet blocks switching screens.
// The monitor has sole use of the app's I2C session and history until joined.
// It never touches the applet manager, OMM, rendering, files or input.
static atomic_bool monitor_stop, monitor_started;
static atomic_uint current_mode;
static bool lost_observation;
static uint64_t max_interval;
static uint32_t display_rc=PicSkipped;
static struct { u32 first, second; } display_size;
static uint64_t tv_observed_at;

static void monitorPort(void *arg) {
    const Port expected=*(Port*)arg;
    // Match power, cable side, host role, attachment and fault bits.
    const uint16_t mask=0xffffu ^ 0x0070u;
    uint64_t last=clockMs();
    do {
        Port p={.mode=atomic_load(&current_mode),.cradle=255};
        u8 b[2]={0};
        p.rc=readReg(0x03,b,2);
        if (!p.rc) {
            p.status=b[0] | b[1]<<8;
            p.rc=readReg(0x18,b,2);
            if (!p.rc) p.dp=b[0] | b[1]<<8;
        }
        note(&p,NoAction,0,NULL);
        uint64_t now=clockMs();
        if (now-last>max_interval) max_interval=now-last;
        last=now;
        if (p.rc || max_interval>500 || ((p.status ^ expected.status) & mask))
            lost_observation=true;
        if (lost_observation || (p.dp & 0x8080)!=0x8080 || (p.status & 0x70))
            atomic_store(&cancel_request,true);
        atomic_store(&monitor_started,true);
        pauseMs(40);
    } while (!atomic_load(&monitor_stop));
}

static Result startWorker(Thread *thread, void (*fn)(void *), void *arg) {
    Result rc=threadCreate(thread,fn,arg,NULL,0x4000,0x2c,-2);
    if (rc) return rc;
    rc=threadStart(thread);
    if (rc) threadClose(thread);
    return rc;
}

static void joinWorker(Thread *thread) {
    threadWaitForExit(thread);
    threadClose(thread);
}

static void displayReadback(void) {
    // 8 bytes. Retain the raw words separately from the applet canvas.
    Service monitor;
    display_rc=smGetService(&monitor,"omm");
    if (display_rc) return;
    display_rc=serviceDispatchOut(&monitor,50,display_size);
    serviceClose(&monitor);
}
