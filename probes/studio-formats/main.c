// SPDX-License-Identifier: GPL-2.0-or-later
// Studio Lab 0.3 uses no DP, TV-policy or power-control commands.
#include "../studio-lab/audio.h"
#include "speaker.h"
#include <malloc.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <unistd.h>

static FILE *logfile;
static unsigned logno,lines;
static Result host_rc;
static unsigned opened,alts,outputs,layouts;
static bool running=true,timeout,logging;
static const char *message="When Ready, press X once to test the display speakers.";
static UsbHsInterface all[24],available[24];
static uint8_t *cache;
static bool uncached;
static Status last;

uint64_t labNow(void) { return armTicksToNs(armGetSystemTick())/1000000; }

static void openLog(void) {
    for (logno=1;logno<=999;logno++) {
        char name[96];
        snprintf(name,sizeof(name),"sdmc:/switch/StudioLab/speaker-%03u.txt",logno);
        int fd=open(name,O_CREAT|O_EXCL|O_WRONLY,0644);
        if (fd<0) { if (errno==EEXIST) continue;break; }
        logfile=fdopen(fd,"w");
        if (!logfile) close(fd);
        break;
    }
    logging=logfile!=NULL;
}
void recordLab(const char *fmt,...) __attribute__((format(printf,1,2)));
void recordLab(const char *fmt,...) {
    if (!logging || ++lines>3000) { logging=false;return; }
    fprintf(logfile,"%llu ",(unsigned long long)labNow());
    va_list ap;
    va_start(ap,fmt);
    vfprintf(logfile,fmt,ap);
    va_end(ap);
    fputc('\n',logfile);
    if (ferror(logfile) || fflush(logfile)) logging=false;
}

static bool live(void) {
    FILE *f=fopen(STATUS_PATH,"rb");
    Status s={0};
    if (!f) return false;
    bool ok=fread(&s,1,sizeof(s),f)==sizeof(s);
    fclose(f);
    if (!ok || s.magic!=STUDIO_MAGIC || labNow()-s.tick>8500) return false;
    last=s;
    return !s.init_rc && !s.usb_rc && !s.power_rc && !s.policy_rc && s.match &&
           s.stage==Playing && s.policy==2 && s.mode==1 && (s.dp&0x8080)==0x8080;
}
static bool foreground(void) {
    running=running && appletMainLoop();
    return running && appletGetFocusState()==AppletFocusState_InFocus;
}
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

static void inspect(UsbHsClientIfSession *s,unsigned num) {
    UsbHsInterfaceInfo info={0};
    Result rc=usbHsIfGetInterface(s,&info);
    struct usb_interface_descriptor it=info.interface_desc;
    recordLab("idle interface=%u rc=%08X alt=%u class=%u subclass=%u protocol=%u",num,rc,
              it.bAlternateSetting,it.bInterfaceClass,it.bInterfaceSubClass,it.bInterfaceProtocol);
    if (rc || it.bInterfaceNumber!=num || it.bAlternateSetting || it.bInterfaceClass!=1 ||
        it.bInterfaceSubClass!=2 || it.bInterfaceProtocol!=32 || !foreground()) return;
    u16 size=0;
    rc=readConfiguration(s,&size);
    FormatSet fs={0};
    bool parsed=!rc && parseFormats(cache,size,num,&fs);
    recordLab("get_config rc=%08X bytes=%u parsed=%d",rc,size,parsed);
    if (parsed) for (unsigned i=0;i<fs.n;i++) {
        Format *f=fs.v+i;
        recordLab("format interface=%u alt=%u pcm=%u channels=%u slot=%u bits=%u out=%02X packet=%u interval=%u",
            num,f->alt,f->pcm,f->channels,f->slot,f->bits,f->out,f->packet,f->interval);
        if (f->out && f->pcm && f->channels && f->bits && f->bits<=8*f->slot) ++layouts;
    }
    const unsigned limit=parsed?fs.n:12;
    for (unsigned i=0;i<limit && !timeout && foreground();i++) {
        unsigned alt=parsed?fs.v[i].alt:i+1;
        info=(UsbHsInterfaceInfo){0};
        rc=usbHsIfGetAlternateInterface(s,&info,alt);
        it=info.interface_desc;
        recordLab("alternate interface=%u requested=%u rc=%08X returned=%u endpoints=%u",
            num,alt,rc,it.bAlternateSetting,it.bNumEndpoints);
        if (rc && !parsed) break;
        if (rc || it.bInterfaceNumber!=num || it.bAlternateSetting!=alt ||
            it.bInterfaceClass!=1 || it.bInterfaceSubClass!=2 || it.bInterfaceProtocol!=32) continue;
        ++alts;
        for (int j=0;j<30;j++) {
            struct usb_endpoint_descriptor e=j<15?info.output_endpoint_descs[j]:info.input_endpoint_descs[j-15];
            if (!e.bLength) continue;
            bool play=outData(e.bEndpointAddress,e.bmAttributes,e.wMaxPacketSize);
            if (play) ++outputs;
            recordLab("endpoint interface=%u alt=%u addr=%02X attr=%02X max=%u interval=%u playback=%d",
                num,alt,e.bEndpointAddress,e.bmAttributes,e.wMaxPacketSize,e.bInterval,play);
        }
    }
    if (timeout || !foreground()) return;
    rc=usbHsIfGetInterface(s,&info);
    recordLab("after interface=%u rc=%08X alt=%u",num,rc,info.interface_desc.bAlternateSetting);
    if (rc || info.interface_desc.bAlternateSetting) timeout=true;
}
static void scan(void) {
    if (timeout) { message="Inspection halted. Exit with +, then unplug.";return; }
    opened=alts=outputs=layouts=0;
    uint32_t id=0;
    for (unsigned num=3;num<=4;num++) {
        UsbHsInterface *u=findStream(num,&id,num==3);
        if (!u || !foreground()) { recordLab("skipped interface=%u",num);continue; }
        UsbHsClientIfSession session;
        Result rc=usbHsAcquireUsbIf(&session,u);
        recordLab("acquire interface=%u rc=%08X",num,rc);
        if (rc) continue;
        ++opened;
        Candidate c=describe(&session.inf);
        if (acceptStream(c,id) && c.num==num && foreground()) inspect(&session,num);
        usbHsIfClose(&session);
        recordLab("released interface=%u",num);
        if (timeout) break;
    }
    message=timeout?"Inspection halted. Exit with +, then unplug.":
        opened?"Inspection done. Interfaces released. Y tests system audio.":
        "No eligible free stream. Wait for TV and try A again.";
}

// X is the only entry point for direct playback. Keep the control and
// playback handles tied to a single device, including during cleanup.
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
    if (rc || !rateOK(rate) || (confirm && rate!=hz)) return false;
    hz=rate;
    return true;
}

static bool deliver(void) {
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
    while (completed<SpeakerDuration && foreground()) {
        uint64_t now=labNow();
        if (now-start>1800 || now-progress>200) break;
        for (unsigned i=0;i<QueueDepth && submitted<SpeakerDuration;i++) {
            Slot *s=slots+i;
            if (s->busy) continue;
            s->bytes=packetPCM(packets[i],hz,submitted);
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
    return completed==SpeakerDuration;
}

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

static void speakers(void) {
    if (timeout || !logging || !foreground() || !live()) {
        message=timeout?"Exit and unplug before another attempt.":"Wait for Ready before pressing X.";
        return;
    }
    failed=NoFailure;
    restored=deliveryReady=false;
    completed=hz=0;
    recordLab("speaker start");
    bool ok=speakerTrial(true,action);
    recordLab("speaker end ok=%d failed=%u hz=%u packets=%u idle=%d halted=%d",ok,failed,hz,completed,restored,timeout);
    if (timeout) message="Test stopped. Exit with + and unplug.";
    else if (ok) message="Transfer complete. Idle restored. Did you hear both pulses?";
    else if (failed==Claim) message="No free playback and clock pair. No audio sent.";
    else if (failed==Layout) message="Format unverified. No audio sent.";
    else if (failed==ReadClock) message="Clock unverified. No audio sent.";
    else message=restored?"Test stopped. Idle restored.":"Test stopped. Exit and unplug.";
}

int main(void) {
    padConfigureInput(8,HidNpadStyleSet_NpadStandard);
    PadState pad;padInitializeAny(&pad);
    consoleInit(NULL);
    openLog();
    cache=memalign(4096,CacheSize);
    if (cache) {
        Result r=svcSetMemoryAttribute(cache,CacheSize,MemAttr_IsUncached,MemAttr_IsUncached);
        uncached=!r;
        recordLab("control pages uncached=%d rc=%08X",uncached,r);
    }
    host_rc=usbHsInitialize();
    recordLab("start speaker=0.3.3 host=%08X",host_rc);
    AudioCheck audio={.active="Unknown",.output="Unknown",.test="Press Y"};
    uint64_t next=0;
    while (running) {
        if (!foreground()) { svcSleepThread(100000000);continue; }
        padUpdate(&pad);
        u64 down=padGetButtonsDown(&pad);
        if (down&(HidNpadButton_Plus|HidNpadButton_Minus)) break;
        if (down&HidNpadButton_X) speakers();
        else if (down&HidNpadButton_A) scan();
        if (!foreground()) continue;
        if (!timeout && !(down&HidNpadButton_X) && (down&HidNpadButton_Y)) audio=checkAudio(1);
        if (labNow()>=next || down) {
            bool ready=live();
            recordLab("status ready=%d stage=%u mode=%u match=%u role=%u battery=%u",ready,
                      last.stage,last.mode,last.match,last.role,last.battery);
            printf("\x1b[2J\x1b[1;1H\x1b[36m  STUDIO LAB        USB speaker test                   0.3.3\x1b[0m\n\n");
            printf("  Display    %-20s          Service   %s\n",ready?"Ready":"Waiting",stageName(last.stage));
            printf("  Power      %-20s          Battery   %u.%03u%%\n",
                !ready?"See service status":last.role==1?"Into Switch":"From Switch",
                last.battery/1000,last.battery%1000);
            printf("  Audio      Output %-12s    %s\n\n",audio.output,audio.test);
            printf("  X test     %u Hz        %u of 600 packets returned\n\n",hz,completed);
            printf("  A scan     Interfaces released   %u\n",opened);
            printf("  Alternate settings               %u\n",alts);
            printf("  Playback endpoint entries        %u\n",outputs);
            printf("  PCM playback formats             %u\n\n",layouts);
            printf("  %s\n\n",logging?message:"Log unavailable. Exit with + and unplug.");
            printf("  X  Speaker test    A  Inspect    Y  System tone    +  Exit\n\n");
            printf("  Keep connected and stay here until the test finishes.\n");
            consoleUpdate(NULL);
            next=labNow()+2000;
        }
        svcSleepThread(30000000);
    }
    recordLab("end");
    if (!host_rc) usbHsExit();
    if (cache && !timeout && (!uncached || !svcSetMemoryAttribute(cache,CacheSize,MemAttr_IsUncached,0)))
        free(cache);
    if (logfile) fclose(logfile);
    consoleExit(NULL);
    return 0;
}
