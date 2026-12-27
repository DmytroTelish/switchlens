// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

// The policy worker owns the OMM session while running. It never waits on a
// frame, a controller, SD, or the I2C bus. Only automatic mode may be changed.
enum { PicAuto=0, PicTV=2, PicUnknown=255, PicSkipped=0x7fffffff, PicDuration=10000, PicSwitchLimit=5000 };
typedef struct {
    uint8_t before, during, after;
    uint32_t initial_rc, tv_rc, during_rc, reset_rc, final_rc;
    unsigned tries;
    uint64_t start, view, end;
} PictureReport;

static uint32_t readPolicy(uint8_t *v);
static uint32_t setPolicy(uint8_t v);
static uint64_t clockMs(void);
static void pauseMs(unsigned ms);
static bool cancelled(void);
static bool inConsole(void);

static PictureReport runPicture(void) {
    PictureReport r={.before=PicUnknown,.during=PicUnknown,.after=PicUnknown,
        .tv_rc=PicSkipped,.during_rc=PicSkipped,.reset_rc=PicSkipped,.final_rc=PicSkipped};
    r.initial_rc=readPolicy(&r.before);
    if (r.initial_rc || r.before!=PicAuto || cancelled()) return r;

    r.start=clockMs();
    r.tv_rc=setPolicy(PicTV);
    if (r.tv_rc==PicSkipped) { r.start=0; return r; }
    r.during_rc=readPolicy(&r.during);
    if (!r.tv_rc && !r.during_rc && r.during==PicTV) {
        // Mode notification can lag an accepted policy by several seconds.
        while (!cancelled() && !inConsole() &&
               clockMs()-r.start<PicSwitchLimit) pauseMs(20);
        r.view=clockMs();
        while (!cancelled() && clockMs()-r.view<PicDuration &&
               clockMs()-r.start<PicSwitchLimit+PicDuration) pauseMs(20);
    }
    r.end=clockMs();

    // A write can take effect despite a transport error. Check even then.
    // Leave a changed policy alone if another owner has already moved it.
    r.final_rc=readPolicy(&r.after);
    if (!r.final_rc && r.after!=PicTV) return r;
    for (unsigned i=0; i<3; ++i) {
        if (i) {
            pauseMs(100);
            r.final_rc=readPolicy(&r.after);
            if (!r.final_rc && r.after!=PicTV) break;
        }
        ++r.tries;
        r.reset_rc=setPolicy(r.before);
        r.final_rc=readPolicy(&r.after);
        if (!r.final_rc && r.after!=PicTV) break;
    }
    return r;
}
