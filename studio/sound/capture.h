// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>

// Single audio worker, after smInitialize. No calls from the power listener.
// The application mix can be silent on HOME or if a title supplies no samples.
// Copy PCM into the playback queue before returning. Never retain the pointer
// or reenter the capture API from the callback.
typedef void (*CaptureConsumer)(const int16_t *stereo, size_t frames, void *ctx);

// Returns zero on success. Local validation errors are distinct from OS results.
#define CAPTURE_STATE  UINT32_C(0xfa290001)
#define CAPTURE_FORMAT UINT32_C(0xfa290002)
#define CAPTURE_BATCH  UINT32_C(0xfa290003)
uint32_t captureStart(void);
// Up to four 1024-frame stereo PCM16 blocks at 48 kHz. A timeout is normal,
// including an immediate poll with zero. Only the event wait is bounded.
// Stop on any nonzero result, sleep, disconnect or session change.
uint32_t capturePump(uint64_t timeout_ns, CaptureConsumer consume, void *ctx);
uint32_t captureStop(void);
