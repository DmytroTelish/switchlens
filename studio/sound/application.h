// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>

// One monitor thread owns this state. PIDs never go in the diagnostic log.
// The HBL application is the launcher itself in title override mode.
typedef enum { WaitingApp, HaveApp, EndApp } AppState;
typedef struct {
    uint64_t launcher,worker,candidate,since,last;
    AppState state;
    const char *issue;
} ApplicationWait;
enum { AppWaitMs=90000, AppStableMs=600, AppPollGap=1000, AppAbsent=0x20f };

static inline AppState sampleApplication(ApplicationWait *w,uint64_t elapsed,
                                          uint32_t rc,uint64_t pid) {
    if (w->state==EndApp) return EndApp;
    if (!w->launcher || !w->worker || w->launcher==w->worker) w->issue="app_identity";
    else if (rc && (rc&0x3fffff)!=AppAbsent) w->issue="app_query";
    else if (elapsed<w->last) w->issue="app_clock";
    else if (w->state==HaveApp) {
        if (rc || !pid) w->issue="app_gone";
        else if (pid!=w->candidate) w->issue="app_changed";
        else if (elapsed-w->last>AppPollGap) w->issue="app_poll_gap";
    } else if (elapsed>=AppWaitMs) w->issue="app_timeout";
    if (w->issue) return w->state=EndApp;
    if (w->state==HaveApp) {
        w->last=elapsed;
        return HaveApp;
    }
    if (rc || !pid || pid==w->launcher || pid==w->worker) {
        w->candidate=0;
    } else if (w->candidate!=pid || elapsed-w->last>AppPollGap) {
        w->candidate=pid;
        w->since=elapsed;
    } else if (elapsed-w->since>=AppStableMs) {
        w->state=HaveApp;
    }
    w->last=elapsed;
    return w->state;
}
