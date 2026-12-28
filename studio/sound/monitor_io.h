// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "gate.h"
#include "settings.h"

// Only the monitor retries. The transfer loop continues with its last
// atomic mix and remains subject to the independent power and heartbeat gates.
typedef struct {
    const char *stop,*status,*enable,*settings;
    uint64_t (*clockMs)(void);
    bool (*waitMs)(unsigned);
} SoundFiles;
typedef struct {
    bool settingsSeen;
    unsigned statusErrors,statusRecovered,settingsErrors,settingsRecovered;
    int statusErrno,settingsErrno;
} SoundFileStats;

static inline MixRead monitorSettings(const char *path,SoundFileStats *stats,SoundSettings *mix) {
    MixRead result=readMix(path,mix);
    // A first run without a file uses 25%. Once a file has been seen,
    // its disappearance must never unmute or turn a low level back up.
    if (result==MixMissing && !stats->settingsSeen) {
        mix->muted=false;
        return MixOk;
    }
    stats->settingsSeen=true;
    if (result!=MixOk) {
        stats->settingsErrors++;
        stats->settingsErrno=errno;
    }
    return result;
}

static inline const char *pollSoundFiles(const SoundFiles *f,SoundFileStats *stats,SoundSettings *mix) {
    const unsigned pause=20, budget=120;
    uint64_t start=f->clockMs();
    bool retryStatus=false,retrySettings=false;
    for (unsigned waits=0;;waits++) {
        const char *issue=soundStatusIssue(f->stop,f->status,f->enable,f->clockMs);
        if (issue) {
            if (strcmp(issue,"status_open") && strcmp(issue,"status_short") &&
                strcmp(issue,"status_read")) return issue;
            stats->statusErrors++;
            stats->statusErrno=errno;
            // A failed status read did not check whether the service was disabled.
            int enabled=option(f->enable);
            if (enabled!=1) return enabled<0 ? "enable_read" : "disabled";
            retryStatus=true;
        } else {
            if (retryStatus) {
                stats->statusRecovered++;
                retryStatus=false;
            }
            MixRead result=monitorSettings(f->settings,stats,mix);
            if (result==MixOk) {
                if (retrySettings) stats->settingsRecovered++;
                return NULL;
            }
            if (result==MixInvalid) return NULL; // Already muted.
            retrySettings=true;
        }
        // A failed status check cancels playback. A failed settings read
        // publishes mute. Use a shared retry budget, even if failures alternate.
        if (waits>=budget/pause || f->clockMs()-start>budget-pause) return issue;
        if (!f->waitMs(pause)) return "cancelled";
        // Recheck stop, enable, age, mode and device on every retry.
    }
}
