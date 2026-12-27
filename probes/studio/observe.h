// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// HOS and the ROHM controller use opposite numbers for host / device.
static inline const char *os_data(uint32_t role) {
    return role == 1 ? "DFP (host)" : role == 2 ? "UFP (device)" : "unknown";
}
static inline const char *chip_data(uint16_t status) {
    if (!(status & 0x0080)) return "detached";
    switch ((status >> 8) & 3) {
        case 1: return "UFP (device)";
        case 2: return "DFP (host)";
        case 3: return "accessory";
        default: return "unknown";
    }
}
static inline const char *power_role(uint32_t role) {
    return role == 1 ? "sink" : role == 2 ? "source" : "unknown";
}

// The first fixed 5 V supply advertises dual-role data. The selected
// higher-voltage supply does not have to repeat that flag.
static inline uint32_t le32(const uint8_t *b) {
    return b[0] | (uint32_t)b[1]<<8 | (uint32_t)b[2]<<16 | (uint32_t)b[3]<<24;
}
static inline bool valid_caps(const uint8_t b[29]) {
    if (!b[0] || b[0] > 28 || (b[0] % 4)) return false;
    uint32_t first = le32(b+1);
    return !(first >> 30) && ((first >> 10) & 1023) == 100;
}

typedef struct {
    uint32_t power, charger, voltage, current, pdo, rdo;
} PowerState;
_Static_assert(sizeof(PowerState) == 0x18, "usb:pm power state layout");

typedef struct {
    uint32_t power_rc, data_rc, psm_rc, status_rc, dp_rc, caps_rc, resolution_rc;
    PowerState pm;
    uint32_t data, psm_role, psm_type, limit_mv, limit_ma, mode;
    int32_t width, height;
    uint32_t status, dp, cap_bytes, caps[7];
    uint32_t cradle_rc, cradle, enough_rc, enough;
} Snapshot;

enum { History = 1200, Skipped = 0x7fffffff };
typedef struct {
    uint32_t ms;
    Snapshot s;
} StudioEvent;

typedef struct {
    StudioEvent events[History];
    unsigned count;
} Trace;

static inline void record(Trace *trace, uint32_t ms, const Snapshot *s) {
    if (trace->count) {
        const StudioEvent *last = &trace->events[(trace->count-1) % History];
        if (ms-last->ms < 1000 && !memcmp(&last->s, s, sizeof(*s))) return;
    }
    trace->events[trace->count++ % History] = (StudioEvent){ms, *s};
}

static inline bool write_trace(FILE *out, const Trace *trace, uint32_t version) {
    fputs("hos,ms,power_rc,data_rc,psm_rc,status_rc,dp_rc,caps_rc,resolution_rc,"
          "power,charger,voltage,current,pdo,rdo,data,psm_role,psm_type,"
          "limit_mv,limit_ma,mode,width,height,status1,dp_status,cap_bytes,"
          "src1,src2,src3,src4,src5,src6,src7,cradle_rc,cradle,enough_rc,enough\n", out);
    unsigned start = trace->count > History ? trace->count-History : 0;
    for (unsigned i=start; i<trace->count; ++i) {
        const StudioEvent *e = &trace->events[i % History];
        const Snapshot *s = &e->s;
        fprintf(out, "%u.%u.%u,%u,%08x,%08x,%08x,%08x,%08x,%08x,%08x,"
                     "%u,%u,%u,%u,%08x,%08x,%u,%u,%u,%u,%u,%u,%d,%d,%04x,%04x,%u",
                (version>>16)&255,(version>>8)&255,version&255,e->ms,
                s->power_rc,s->data_rc,s->psm_rc,s->status_rc,s->dp_rc,s->caps_rc,s->resolution_rc,
                s->pm.power,s->pm.charger,s->pm.voltage,s->pm.current,s->pm.pdo,s->pm.rdo,
                s->data,s->psm_role,s->psm_type,s->limit_mv,s->limit_ma,s->mode,s->width,s->height,
                s->status,s->dp,s->cap_bytes);
        for (unsigned j=0; j<7; ++j) fprintf(out, ",%08x",s->caps[j]);
        fprintf(out,",%08x,%u,%08x,%u\n",s->cradle_rc,s->cradle,s->enough_rc,s->enough);
    }
    return !ferror(out);
}
