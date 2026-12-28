// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../studio/observe.h"

typedef struct {
    uint32_t rc, data, mode, cradle;
    PowerState power;
    uint16_t status, dp;
    bool allow_input_power;
} Port;

typedef enum {
    NeedUnplug, WaitHost, Armed, Entering, Configuring, Watching,
    Stopping, Exiting, Finished
} LinkPhase;

typedef enum {
    NoAction, ReadBefore, Enter, ReadCaps, ConfirmCaps, SetPins,
    Configure, ExitDP
} LinkAction;

typedef struct {
    LinkPhase phase;
    uint64_t since, last_tick, high_since;
    uint16_t side, initial_result;
    uint32_t pdo, rdo;
    uint8_t before[5], caps[5], pin;
    bool timing, busy_seen, attempted, ready_seen, interrupted, require_c;
    bool retain_tv; // Only for the service's bounded, already-owned TV resume.
    uint32_t initial_role;
    const char *result, *cleanup;
} LinkTest;

// Platform adapter. No generic register, role or policy commands.
uint32_t linkPerform(LinkAction a, uint8_t bytes[5], uint8_t pin);
bool linkAttached(const LinkTest *t, const Port *p);
bool linkCanAct(const LinkTest *t, const Port *p, LinkAction a, uint8_t pin);
const char *linkGuard(const Port *p);
const char *linkResumeGuard(const Port *p);
uint8_t linkPin(const uint8_t msg[5]);
void linkStep(LinkTest *t, const Port *p, uint64_t now, bool press, bool cancel);
