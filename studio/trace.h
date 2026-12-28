// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>

typedef struct {
    uint64_t ms;
    unsigned generation;
    const char *event;
    uint32_t rc,a,b,c,d;
} TraceRow;

enum { TraceCount=128 };
typedef struct {
    TraceRow rows[TraceCount];
    atomic_uint head,tail,dropped;
} TraceQueue;

// Each queue has one writer. The power listener only stores fixed-size
// records in memory. Never wait for the main thread to drain a full queue.
_Static_assert(ATOMIC_INT_LOCK_FREE==2,"Power events require lock-free counters");
static inline void tracePush(TraceQueue *q,TraceRow v) {
    unsigned head=atomic_load(&q->head);
    if (head-atomic_load(&q->tail)>=TraceCount) {
        atomic_fetch_add(&q->dropped,1);
        return;
    }
    q->rows[head%TraceCount]=v;
    atomic_store(&q->head,head+1);
}
static inline bool tracePop(TraceQueue *q,TraceRow *v) {
    unsigned tail=atomic_load(&q->tail);
    if (tail==atomic_load(&q->head)) return false;
    *v=q->rows[tail%TraceCount];
    atomic_store(&q->tail,tail+1);
    return true;
}
static inline unsigned traceLost(TraceQueue *q) {
    return atomic_exchange(&q->dropped,0);
}
static inline bool traceLine(char *s,size_t n,const TraceRow *v) {
    int m=snprintf(s,n,"%llu,%u,%s,%08X,%u,%u,%u,%u\n",
        (unsigned long long)v->ms,v->generation,v->event,v->rc,v->a,v->b,v->c,v->d);
    return m>0 && (size_t)m<n;
}
// AC power-state wake flag. Value 2 denotes an unavailable reading.
static inline unsigned wakeSetting(uint32_t rc,uint32_t bits) {
    return rc?2:(bits>>1)&1;
}
static inline uint32_t clockGap(int64_t start,int64_t end,bool same) {
    if (!same || start<0 || end<start || end-start>=UINT32_MAX) return UINT32_MAX;
    return (uint32_t)(end-start);
}
