// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Both clients supply their own liveness, logging and packet source.
static Candidate describe(const UsbHsInterface *u) {
    struct usb_interface_descriptor i=u->inf.interface_desc;
    return (Candidate){.vid=u->device_desc.idVendor,.pid=u->device_desc.idProduct,
        .cfg=u->config_desc.bConfigurationValue,.device=u->deviceID,.num=i.bInterfaceNumber,
        .alt=i.bAlternateSetting,.cls=i.bInterfaceClass,.sub=i.bInterfaceSubClass,
        .protocol=i.bInterfaceProtocol,.handle=u->inf.ID};
}

// Never borrow a session from an active driver. Require one attached
// Studio Display and an idle AudioStreaming interface in both lists.
static bool eligible(Candidate c,uint32_t id,unsigned num) {
    return num==2?speakerInterface(c,id,2):acceptStream(c,id) && c.num==num;
}
static UsbHsInterface *findStream(unsigned number,uint32_t *id,bool first) {
    if (!foreground() || host_rc || !logging || timeout || !live()) return NULL;
    UsbHsInterfaceFilter filter={
        .Flags=UsbHsInterfaceFilterFlags_idVendor|UsbHsInterfaceFilterFlags_idProduct|
               UsbHsInterfaceFilterFlags_bcdDevice_Max,
        .idVendor=AppleVendor,.idProduct=StudioProduct,.bcdDevice_Max=0xffff
    };
    s32 count=0;
    Result rc=usbHsQueryAllInterfaces(&filter,all,sizeof(all),&count);
    if (rc || count<1 || count>=24) {
        recordLab("query all rc=%08X count=%d",rc,(int)count);
        return NULL;
    }
    if (first) *id=all[0].deviceID;
    int found=-1;
    for (s32 i=0;i<count;i++) {
        Candidate c=describe(&all[i]);
        if (c.device!=*id || c.vid!=AppleVendor || c.pid!=StudioProduct) return NULL;
        if (c.num!=number) continue;
        if (found!=-1 || !eligible(c,*id,number)) return NULL;
        found=i;
    }
    if (found<0) return NULL;
    count=0;
    rc=usbHsQueryAvailableInterfaces(&filter,available,sizeof(available),&count);
    recordLab("query available interface=%u rc=%08X count=%d",number,rc,(int)count);
    if (rc || count<1 || count>=24) return NULL;
    UsbHsInterface *result=NULL;
    for (s32 i=0;i<count;i++) {
        Candidate c=describe(&available[i]);
        if (c.device!=*id || c.vid!=AppleVendor || c.pid!=StudioProduct) return NULL;
        if (c.num!=number) continue;
        if (result || c.handle<0 || !eligible(c,*id,number)) return NULL;
        if (number!=2 && !availableStream(describe(&all[found]),c)) return NULL;
        result=&available[i];
    }
    return result;
}

// Only device-to-host descriptor and UAC2 sampling frequency reads.
typedef struct { u8 request_type,request; u16 value,index,length; u64 buffer; } ReadRequest;
static Result fetch(UsbHsClientIfSession *s,u16 bytes,bool clock) {
    if (!cache || timeout || (clock ? bytes!=4 : (bytes<9 || bytes>CacheSize))) return Skipped;
    const ReadRequest req=clock ? (ReadRequest){0xa1,1,0x0100,0x2902,4,(u64)cache}
                                : (ReadRequest){0x80,6,0x0200,0,bytes,(u64)cache};
    memset(cache,0,CacheSize);
    if (!uncached) armDCacheFlush(cache,CacheSize);
    __asm__ volatile ("dsb sy" ::: "memory");
    serviceAssumeDomain(&s->s);
    Result rc=serviceDispatchIn(&s->s,5,req);
    if (rc) return rc;
    rc=eventWait(&s->eventCtrlXfer,750000000);
    if (rc) { timeout=true;return rc; } // Do not reuse a pending buffer.
    eventClear(&s->eventCtrlXfer);
    UsbHsXferReport r={0};
    rc=serviceDispatch(&s->s,7,.buffer_attrs={SfBufferAttr_Out|SfBufferAttr_HipcMapAlias},
                       .buffers={{&r,sizeof(r)}});
    if (rc) { timeout=true;return rc; }
    if (r.res || r.transferredSize!=bytes) {
        recordLab("control transfer rc=%08X requested=%u actual=%u",r.res,bytes,r.transferredSize);
        return r.res?r.res:Skipped;
    }
    __asm__ volatile ("dsb sy" ::: "memory");
    if (!uncached) armDCacheFlush(cache,CacheSize);
    return 0;
}

// The host interface's cached wTotalLength can disagree with the live
// GET_DESCRIPTOR response. Trust only a complete, stable two-stage read.
static Result readConfiguration(UsbHsClientIfSession *s,u16 *size) {
    *size=0;
    Result rc=fetch(s,9,false);
    if (rc) return rc;
    uint8_t header[9];
    memcpy(header,cache,9);
    *size=descriptorLength(header,9);
    recordLab("header cached=%u live=%u cfg=%u interfaces=%u",s->inf.config_desc.wTotalLength,
              *size,header[5],header[4]);
    if (!*size || !foreground() || !logging) return Skipped;
    rc=fetch(s,*size,false);
    if (rc) return rc;
    if (!sameHeader(header,cache,*size)) {
        recordLab("header changed total=%u cfg=%u",descriptorLength(cache,*size),cache[5]);
        return Skipped;
    }
    return 0;
}

// Record structural diagnostics only. Never use partial records for playback.
static void explainLayout(unsigned size) {
    unsigned pos=9,linesLeft=20;
    while (pos<size && linesLeft) {
        const uint8_t *b=cache+pos;
        unsigned len=b[0],type=pos+1<size?b[1]:0;
        if (len<2 || len>size-pos || (type==4 && len<9)) {
            recordLab("malformed pos=%u len=%u type=%u remaining=%u",pos,len,type,size-pos);
            break;
        }
        if (type==4) {
            recordLab("descriptor pos=%u num=%u alt=%u class=%u sub=%u",pos,b[2],b[3],b[5],b[6]);
            --linesLeft;
        }
        pos+=len;
    }
}

static UsbHsClientIfSession control,play;
static UsbHsClientEpSession ep;
static struct usb_endpoint_descriptor endpoint;
static uint32_t speakerID,hz,completed;
static bool restored,deliveryReady;
static Step failed;
static uint8_t packets[QueueDepth][4096] __attribute__((aligned(4096)));

static bool exactEndpoint(struct usb_endpoint_descriptor e) {
    return e.bLength==7 && e.bDescriptorType==5 && e.bEndpointAddress==2 &&
           e.bmAttributes==13 && e.wMaxPacketSize==576 && e.bInterval==4;
}
static bool playbackInfo(UsbHsInterfaceInfo *info,bool active) {
    struct usb_interface_descriptor i=info->interface_desc;
    if (i.bInterfaceNumber!=4 || i.bAlternateSetting!=active || i.bInterfaceClass!=1 ||
        i.bInterfaceSubClass!=2 || i.bInterfaceProtocol!=32 || i.bNumEndpoints!=active)
        return false;
    unsigned count=0;
    for(unsigned j=0;j<30;j++) {
        struct usb_endpoint_descriptor e=j<15?info->output_endpoint_descs[j]:info->input_endpoint_descs[j-15];
        if (!e.bLength) continue;
        if (!active || !exactEndpoint(e)) return false;
        endpoint=e;
        count++;
    }
    return count==(unsigned)active;
}

static bool acquirePair(void) {
    UsbHsInterface *u=findStream(4,&speakerID,true);
    if (!u || !foreground() || u->config_desc.wTotalLength!=1116) return false;
    Result rc=usbHsAcquireUsbIf(&play,u);
    recordLab("claim playback rc=%08X",rc);
    if (rc) return false;
    if (speakerInterface(describe(&play.inf),speakerID,4) && play.inf.config_desc.wTotalLength==1116) {
        u=findStream(2,&speakerID,false);
        if (u && foreground() && u->config_desc.wTotalLength==1116) {
            rc=usbHsAcquireUsbIf(&control,u);
            recordLab("claim control rc=%08X",rc);
            if (!rc) {
                if (speakerInterface(describe(&control.inf),speakerID,2) &&
                    control.inf.config_desc.wTotalLength==1116) return true;
                usbHsIfClose(&control);
            }
        }
    }
    usbHsIfClose(&play);
    recordLab("pair unavailable, released");
    return false;
}

static bool stillHere(void) {
    if (timeout || !logging || !foreground() || !live()) return false;
    s32 n=0;
    Result rc=usbHsQueryAcquiredInterfaces(all,sizeof(all),&n);
    if (rc || n!=2) { recordLab("acquired rc=%08X count=%d",rc,(int)n); return false; }
    bool foundControl=false,foundPlayback=false;
    for (int i=0;i<n;i++) {
        Candidate c=describe(&all[i]);
        if (c.device!=speakerID || c.vid!=AppleVendor || c.pid!=StudioProduct ||
            c.cfg!=1 || c.cls!=1 || c.protocol!=32) return false;
        if (c.handle==control.ID && c.num==2 && c.sub==1) foundControl=true;
        if (c.handle==play.ID && c.num==4 && c.sub==2) foundPlayback=true;
    }
    return foundControl && foundPlayback;
}

static bool readLayout(void) {
    UsbHsInterfaceInfo info={0};
    Result rc=usbHsIfGetInterface(&play,&info);
    bool idle=!rc && playbackInfo(&info,false);
    recordLab("idle rc=%08X exact=%d",rc,idle);
    if (!idle || !foreground()) return false;
    rc=usbHsIfGetAlternateInterface(&play,&info,1);
    bool exact=!rc && playbackInfo(&info,true);
    recordLab("alt1 rc=%08X exact=%d",rc,exact);
    if (!exact || !foreground()) return false;
    u16 size=0;
    rc=readConfiguration(&play,&size);
    if (rc) { recordLab("layout read rc=%08X",rc);return false; }
    bool ok=speakerLayout(cache,size);
    if (!ok) explainLayout(size);
    size_t pos=9,limit=audioLimit(cache,size);
    recordLab("audio boundary=%u total=%u",(unsigned)limit,size);
    while(pos<limit && cache[pos]>=2 && cache[pos]<=limit-pos &&
          (cache[pos+1]!=4 || cache[pos]>=9)) pos+=cache[pos];
    recordLab("layout exact=%d len=%u type=%u total=%u cfg=%u end=%u next_len=%u next_type=%u",ok,
        cache[0],cache[1],cache[2]+256u*cache[3],cache[5],(unsigned)pos,
        pos<size?cache[pos]:0,pos+1<size?cache[pos+1]:0);
    return ok;
}

static bool clockRead(bool confirm) {
    // UAC2 GET_CUR sampling frequency for clock entity 0x29, AC interface 2.
    Result rc=fetch(&control,4,true);
    unsigned rate=rc?0:cache[0]|(unsigned)cache[1]<<8|(unsigned)cache[2]<<16|(unsigned)cache[3]<<24;
    recordLab("clock confirm=%d rc=%08X Hz=%u",confirm,rc,rate);
    if (rc || !playbackRate(rate) || (confirm && rate!=hz)) return false;
    hz=rate;
    return true;
}

#include "transfer.h"
static bool deliver(void);

static bool action(Step s) {
    UsbHsInterfaceInfo info={0};
    Result rc=0;
    bool ok=false;
    if (s>=Layout && s<=Send && !stillHere()) {
        if (failed==NoFailure) failed=s;
        return false;
    }
    switch(s) {
        case Claim: ok=acquirePair();break;
        case Layout: ok=readLayout();break;
        case ReadClock: ok=clockRead(false);break;
        case Select:
            rc=usbHsIfSetInterface(&play,&info,1);
            ok=!rc && playbackInfo(&info,true);
            break;
        case ActiveCheck:
            rc=usbHsIfGetInterface(&play,&info);
            ok=!rc && playbackInfo(&info,true);
            break;
        case ConfirmClock: ok=clockRead(true);break;
        case OpenPlayback:
            rc=usbHsIfOpenUsbEp(&play,&ep,QueueDepth,576,&endpoint);
            ok=!rc;
            deliveryReady=ok && exactEndpoint(ep.desc);
            break;
        case Send:
            ok=deliveryReady && deliver();
            if (!ok) timeout=true; // Quarantine all slots until process exit.
            break;
        case ClosePlayback: usbHsEpClose(&ep);ok=true;break;
        case Restore:
            rc=usbHsIfSetInterface(&play,&info,0);
            ok=!rc;
            break;
        case IdleCheck:
            rc=usbHsIfGetInterface(&play,&info);
            restored=ok=!rc && playbackInfo(&info,false);
            if (!restored) timeout=true;
            break;
        case Release: usbHsIfClose(&control);usbHsIfClose(&play);ok=true;break;
        default: return false;
    }
    if (!ok && failed==NoFailure) failed=s;
    recordLab("speaker step=%u rc=%08X ok=%d",s,rc,ok);
    return ok;
}
