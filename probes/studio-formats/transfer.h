// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
typedef unsigned (*PacketSource)(uint8_t *out,unsigned rate,unsigned ms);
static bool streamPackets(unsigned duration,PacketSource nextPacket,bool (*drain)(void)) {
    Slot slots[QueueDepth]={0};
    unsigned submitted=0;
    u32 a=0,b=0;
    uint64_t then=labNow();
    Result frameRc=usbHsIfGetCurrentFrame(&play,&a);
    if (!frameRc) {
        svcSleepThread(16000000);
        frameRc=usbHsIfGetCurrentFrame(&play,&b);
    }
    uint64_t elapsed=labNow()-then;
    if (frameRc || !framePace(a,b,elapsed)) {
        recordLab("frame pace rc=%08X before=%u after=%u elapsed=%llu",frameRc,a,b,(unsigned long long)elapsed);
        return false;
    }
    const uint64_t start=labNow();
    uint64_t progress=start;
    while (completed<duration && foreground()) {
        // Stop submitting on a manual stop, keeping every pending slot
        // alive until its completion report. Link and sleep faults still abort.
        uint64_t now=labNow();
        if (now-start>duration+1200 || now-progress>200) break;
        for (unsigned i=0;i<QueueDepth && submitted<duration;i++) {
            Slot *s=slots+i;
            if (s->busy) continue;
            if (drain && drain()) { duration=submitted;break; }
            s->bytes=nextPacket(packets[i],hz,submitted);
            if (!s->bytes || s->bytes>576) return false;
            armDCacheFlush(packets[i],4096);
            s->tag=1+submitted;
            // One isochronous packet per request lets each completion
            // own one page and one token even when reports arrive together.
            u32 frame=scheduledFrame(b,submitted);
            Result rc=usbHsEpBatchBufferAsync(&ep,packets[i],&s->bytes,1,s->tag,0,frame,&s->id);
            if (rc) { recordLab("post rc=%08X packet=%u frame=%u",rc,submitted,frame);return false; }
            s->busy=true;
            ++submitted;
        }
        if (completed==duration) break;
        Result rc=eventWait(&ep.eventXfer,150000000);
        if (rc) { recordLab("wait rc=%08X",rc);return false; }
        eventClear(&ep.eventXfer);
        UsbHsXferReport r[QueueDepth]={0};
        u32 count=0;
        rc=usbHsEpGetXferReport(&ep,r,QueueDepth,&count);
        if (rc || count>QueueDepth) {
            recordLab("reports rc=%08X count=%u",rc,count);
            return false;
        }
        for (unsigned i=0;i<count;i++) {
            if (r[i].res || !completePacket(slots,r[i].xferId,r[i].id,r[i].requestedSize,r[i].transferredSize)) {
                recordLab("packet mismatch rc=%08X id=%u tag=%llu req=%u done=%u",r[i].res,
                    r[i].xferId,(unsigned long long)r[i].id,r[i].requestedSize,r[i].transferredSize);
                return false;
            }
            ++completed;
            progress=labNow();
        }
    }
    recordLab("scheduled first=%u elapsed=%llu submitted=%u",scheduledFrame(b,0),
              (unsigned long long)(labNow()-start),submitted);
    return completed==duration;
}
