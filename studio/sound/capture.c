// SPDX-License-Identifier: GPL-2.0-or-later
#include "capture.h"
#include <stdbool.h>
#include <string.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

enum { Pages=4, Frames=1024, Channels=2, MaxWaitNs=10000000 };
static _Alignas(4096) int16_t pcm[Pages][Frames * Channels];
_Static_assert(sizeof pcm[0]==4096,"audrec requires whole pages");

static AudrecRecorder recorder;
static Event ready;
static bool initialized, opened, registered, running;

static uint32_t enqueue(unsigned i) {
    memset(pcm[i],0,sizeof pcm[i]);
    FinalOutputRecorderBuffer page={
        .sample_buffer_ptr=(uintptr_t)pcm[i],
        .sample_buffer_capacity=sizeof pcm[i],
        .data_size=sizeof pcm[i]
    };
    // libnx copies this descriptor synchronously. Only the aligned PCM page
    // and its opaque client tag are held by the recorder across calls.
    return audrecRecorderAppendFinalOutputRecorderBuffer(&recorder,page.sample_buffer_ptr,&page);
}

uint32_t captureStop(void) {
    uint32_t rc=running ? audrecRecorderStop(&recorder) : 0;
    if (registered) eventClose(&ready);
    if (opened) audrecRecorderClose(&recorder);
    if (initialized) audrecExit();
    running=registered=opened=initialized=false;
    memset(pcm,0,sizeof pcm);
    return rc;
}

uint32_t captureStart(void) {
    if (initialized) return CAPTURE_STATE;
    uint32_t rc=audrecInitialize();
    if (rc) return rc;
    initialized=true;
    FinalOutputRecorderParameter request={.sample_rate=48000,.channel_count=Channels};
    FinalOutputRecorderParameterInternal format={0};
    rc=audrecOpenFinalOutputRecorder(&recorder,&request,0,&format);
    if (rc) goto fail;
    opened=true;
    if (format.sample_rate!=48000 || format.channel_count!=Channels ||
        format.sample_format!=PcmFormat_Int16) {
        rc=CAPTURE_FORMAT;
        goto fail;
    }
    rc=audrecRecorderRegisterBufferEvent(&recorder,&ready);
    if (rc) goto fail;
    registered=true;
    for (unsigned i=0;i<Pages;i++) {
        rc=enqueue(i);
        if (rc) goto fail;
    }
    rc=audrecRecorderStart(&recorder);
    if (rc) goto fail;
    running=true;
    return 0;
fail:
    captureStop();
    return rc;
}

uint32_t capturePump(uint64_t timeout_ns,CaptureConsumer consume,void *ctx) {
    if (!running || !consume) return CAPTURE_STATE;
    if (timeout_ns>MaxWaitNs) timeout_ns=MaxWaitNs;
    uint32_t rc=eventWait(&ready,timeout_ns);
    if (R_VALUE(rc)==KERNELRESULT(TimedOut)) return 0;
    if (rc) return rc;

    u64 clients[Pages]={0}, count=Pages, released=0;
    rc=audrecRecorderGetReleasedFinalOutputRecorderBuffers(&recorder,clients,&count,&released);
    if (rc) return rc;
    if (count>Pages) return CAPTURE_BATCH;
    // Validate every tag before delivering PCM or returning any page to audrec.
    unsigned order[Pages], seen=0;
    for (unsigned j=0;j<count;j++) {
        unsigned i=0;
        while (i<Pages && clients[j]!=(uintptr_t)pcm[i]) i++;
        if (i==Pages || (seen & (1u<<i))) return CAPTURE_BATCH;
        seen|=1u<<i;
        order[j]=i;
    }
    for (unsigned j=0;j<count;j++) {
        consume(pcm[order[j]],Frames,ctx);
        rc=enqueue(order[j]);
        if (rc) return rc;
    }
    return 0;
}
