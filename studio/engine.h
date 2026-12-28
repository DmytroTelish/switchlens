// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../probes/studio-link/link_test.h"

enum { AppleVendor=0x05ac, StudioProduct=0x1114, USBRoute=4, TVRoute=3,
       InternalRoute=1, PreferUSB=0, PreferInternal=1, LeaveSystem=2 };
typedef struct {
    uint32_t rc, id;
    uint16_t vendor, product;
    unsigned devices, interfaces, protocol;
    bool audio;
} UsbMatch;
typedef struct {
    Port port;
    UsbMatch usb;
    uint32_t policy_rc, audio_rc, battery;
    uint8_t policy, preference, audio;
    bool enabled, sleeping, woke, power_valid, charging, normal_wake;
} Input;
typedef enum { WatchingPort, Handshaking, SwitchingTV, Playing, Restoring,
               ClearingDP, WaitReplug } Stage;
typedef enum { NoRefresh, CheckSignal, WaitHandheld, ConfirmHandheld, ConfirmTV } Refresh;
typedef enum { NoBaseline, TimingEmpty, ProvenEmpty, SourceStarting, SourceMatched } Replug;
typedef struct {
    bool tracking, net_gain;
    uint32_t first;
    uint64_t since;
} Trend;
typedef struct {
    Stage stage;
    LinkTest link;
    Trend trend;
    uint32_t usb_id, tv_rc, restore_rc, audio_set_rc, restores;
    uint64_t started, since, lost, retry, played, last, audio_retry;
    uint64_t wake_until;
    uint64_t power_since;
    uint32_t next_pdo,next_rdo;
    uint16_t wake_side;
    Refresh refresh;
    Replug replug;
    uint64_t empty_since;
    uint16_t source_side;
    bool was_playing, waiting_sink, sink_resume, empty_before_sleep, source_wake;
    bool observed, owned, tried_audio, sleeping, usb_seen;
    uint8_t previous_audio, requested_audio;
    const char *reason;
} Engine;

static inline bool actionFresh(uint64_t then,uint64_t now) {
    return now-then<=500;
}
void observePolicy(Engine *e,uint8_t policy,bool cradle);
bool displayMatch(const Input *in);
bool discoveryAwake(Engine *e,bool woke,uint64_t ms);
bool knownSignal(const Port *p);
bool initialStatus(const Engine *e,const Port *p);
bool resumeValid(const Engine *e,const Input *in,uint64_t ms);
bool refreshValid(const Engine *e,const Input *in,uint64_t ms,uint8_t policy);
uint32_t studioPolicy(uint8_t value);
uint32_t studioRoute(uint8_t target);
void step(Engine *e,const Input *in,uint64_t ms);
