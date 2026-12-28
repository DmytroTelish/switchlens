// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

typedef enum { PanelPoll, PanelStart, PanelStop } PanelAction;
typedef enum {
    PanelWaiting, PanelReady, PanelStarting, PanelRunning, PanelStopping,
    PanelReset, PanelBlocked, PanelError
} PanelState;
typedef struct { PanelState state; uint32_t rc; } PanelResult;
#ifdef __cplusplus
extern "C"
#endif
PanelResult soundPanel(PanelAction action);
