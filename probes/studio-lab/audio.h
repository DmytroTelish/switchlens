// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <switch.h>
#include "lab.h"

typedef struct { const char *active,*output,*test; unsigned routes; Result rc; } AudioCheck;
uint64_t labNow(void);
void recordLab(const char *fmt,...) __attribute__((format(printf,1,2)));
AudioCheck checkAudio(unsigned tone);
