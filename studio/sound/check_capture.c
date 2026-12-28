// SPDX-License-Identifier: GPL-2.0-or-later
// Host test. Substitute only the libnx boundary and run the real recorder logic.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t u64;
typedef uint32_t Result;
typedef struct { bool open; } AudrecRecorder, Event;
typedef struct { uint32_t sample_rate, channel_count; } FinalOutputRecorderParameter;
typedef struct { uint32_t sample_rate, channel_count, sample_format, state; } FinalOutputRecorderParameterInternal;
typedef struct {
    u64 released_ns, next_buffer_ptr, sample_buffer_ptr, sample_buffer_capacity, data_size, data_offset;
} FinalOutputRecorderBuffer;
enum { PcmFormat_Int16=2, TestError=0x4232, TimedOut=0xea01 };
#define KERNELRESULT(x) (x)
#define R_VALUE(x) ((x)&0x3fffff)

static struct {
    bool initialized, open, event, active;
    unsigned calls, fail;
    FinalOutputRecorderParameterInternal format;
    int16_t *pages[4];
    u64 queued[4], count, returned[4], wait;
    Result wait_error;
} os;

static Result step(void) { return ++os.calls==os.fail ? TestError : 0; }
Result audrecInitialize(void) {
    assert(!os.initialized);
    if (step()) return TestError;
    os.initialized=true;
    return 0;
}
void audrecExit(void) {
    assert(os.initialized);
    os.initialized=false;
}
Result audrecOpenFinalOutputRecorder(AudrecRecorder *r, FinalOutputRecorderParameter *p,
                                     u64 aruid, FinalOutputRecorderParameterInternal *out) {
    assert(os.initialized && !os.open);
    assert(aruid==0 && p->sample_rate==48000 && p->channel_count==2);
    if (step()) return TestError;
    *out=os.format;
    r->open=os.open=true;
    return 0;
}
void audrecRecorderClose(AudrecRecorder *r) {
    assert(r->open && os.open);
    r->open=os.open=os.active=false;
    memset(os.queued,0,sizeof os.queued);
}
Result audrecRecorderRegisterBufferEvent(AudrecRecorder *r, Event *ev) {
    assert(r->open && !os.event);
    if (step()) return TestError;
    ev->open=os.event=true;
    return 0;
}
void eventClose(Event *ev) {
    assert(ev->open && os.event);
    ev->open=os.event=false;
}
Result eventWait(Event *ev, u64 ns) {
    assert(ev->open && os.active);
    os.wait=ns;
    return step() ? TestError : os.wait_error;
}
Result audrecRecorderStart(AudrecRecorder *r) {
    assert(r->open && !os.active);
    if (step()) return TestError;
    os.active=true;
    return 0;
}
Result audrecRecorderStop(AudrecRecorder *r) {
    assert(r->open && os.active);
    os.active=false;
    return step();
}
Result audrecRecorderAppendFinalOutputRecorderBuffer(AudrecRecorder *r,u64 client,
                                                     FinalOutputRecorderBuffer *p) {
    assert(r->open && client && p->sample_buffer_ptr && !(p->sample_buffer_ptr%4096));
    assert(!p->data_offset && p->data_size==4096 && p->sample_buffer_capacity==4096);
    if (step()) return TestError;
    int16_t *page=(int16_t *)(uintptr_t)p->sample_buffer_ptr;
    int vacant=-1;
    for (int i=0;i<4;i++) {
        assert(!os.queued[i] || (os.queued[i]!=client && os.pages[i]!=page));
        if (!os.queued[i] && vacant<0) vacant=i;
    }
    assert(vacant>=0);
    os.pages[vacant]=page;
    os.queued[vacant]=client;
    return 0;
}
Result audrecRecorderGetReleasedFinalOutputRecorderBuffers(AudrecRecorder *r,u64 *clients,
                                                            u64 *count,u64 *released) {
    assert(r->open && os.active && *count==4);
    if (step()) return TestError;
    *count=os.count;
    *released=12345;
    for (unsigned i=0;i<os.count && i<4;i++) {
        clients[i]=os.returned[i];
        for (int j=0;j<4;j++)
            if (clients[i]==os.queued[j]) os.queued[j]=0;
    }
    return 0;
}

#include "capture.c"

static int16_t seen[8];
static size_t blocks;
static void collect(const int16_t *pcm,size_t frames,void *ctx) {
    assert(ctx==seen && frames==1024 && blocks<4);
    seen[2*blocks]=pcm[0];
    seen[2*blocks+1]=pcm[2047];
    blocks++;
}
static void fresh(void) {
    assert(!os.initialized && !os.open && !os.event && !os.active);
    memset(&os,0,sizeof os);
    os.format=(FinalOutputRecorderParameterInternal){48000,2,2,1};
    blocks=0;
}
static void stop(void) {
    assert(!captureStop() && !captureStop());
    for (int i=0;i<4;i++)
        if (os.pages[i]) for (int j=0;j<2048;j++) assert(!os.pages[i][j]);
    fresh();
}

int main(void) {
    fresh();
    assert(capturePump(0,collect,seen)!=0);
    assert(captureStart()==0);
    assert(captureStart()!=0 && os.active);
    os.wait_error=TimedOut;
    assert(!capturePump(UINT64_MAX,collect,seen) && blocks==0 && os.wait==10000000);
    os.wait_error=0;
    assert(!capturePump(0,collect,seen) && blocks==0 && os.wait==0);
    os.count=4;
    for (int i=0;i<4;i++) {
        os.returned[i]=os.queued[3-i];
        os.pages[i][0]=(int16_t)(-32768+i);
        os.pages[i][2047]=(int16_t)(32767-i);
    }
    assert(!capturePump(4000000,collect,seen));
    assert(blocks==4 && os.wait==4000000);
    const int16_t want[]={-32765,32764,-32766,32765,-32767,32766,-32768,32767};
    assert(!memcmp(seen,want,sizeof seen));
    blocks=0;
    os.count=1;
    os.returned[0]=os.queued[1];
    assert(os.returned[0] && !capturePump(0,collect,seen));
    assert(blocks==1 && seen[0]==0 && seen[1]==0);
    stop();

    // Reject format drift before the recorder starts.
    for (int i=0;i<3;i++) {
        if (i==0) os.format.sample_rate=44100;
        if (i==1) os.format.channel_count=6;
        if (i==2) os.format.sample_format=5;
        assert(captureStart()!=0);
        fresh();
    }
    // Failed init, open, event, each queued buffer and start must release ownership.
    for (unsigned i=1;i<=8;i++) {
        os.fail=i;
        assert(captureStart()==TestError);
        fresh();
    }
    for (unsigned i=1;i<=3;i++) {
        assert(!captureStart());
        os.fail=os.calls+i;
        os.count=1;
        os.returned[0]=os.queued[0];
        assert(capturePump(0,collect,seen)==TestError);
        stop();
    }
    // No partial delivery of a malformed batch.
    for (int i=0;i<4;i++) {
        assert(!captureStart());
        os.count=i==0 ? 5 : 2;
        os.returned[0]=os.queued[3];
        os.returned[1]=i==1 ? os.returned[0] : i==2 ? 0 : UINT64_MAX;
        assert(capturePump(0,collect,seen)!=0 && blocks==0);
        stop();
    }
    assert(!captureStart());
    os.fail=os.calls+1;
    assert(captureStop()==TestError);
    fresh();
    puts("Capture passed stereo ordering, timeout, silence, format, buffer ownership and failure cleanup.");
}
