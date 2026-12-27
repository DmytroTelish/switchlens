// SPDX-License-Identifier: GPL-2.0-or-later
// Studio Lab 0.2 uses no DP, TV-policy or power-control commands.
#include "../studio-lab/audio.h"
#include "formats.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <unistd.h>

static FILE *logfile;
static unsigned logno,lines;
static Result host_rc;
static unsigned opened,alts,outputs,layouts;
static bool running=true,timeout,logging;
static const char *message="Press A after the picture returns with input power.";
static UsbHsInterface all[24],available[24];
static uint8_t cache[8192] __attribute__((aligned(4096)));
static Status last;

uint64_t labNow(void) { return armTicksToNs(armGetSystemTick())/1000000; }

static void openLog(void) {
    for (logno=1;logno<=999;logno++) {
        char name[96];
        snprintf(name,sizeof(name),"sdmc:/switch/StudioLab/formats-%03u.txt",logno);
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
        if (found!=-1 || !acceptStream(c,*id)) return NULL;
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
        if (result || !availableStream(describe(&all[found]),c)) return NULL;
        result=&available[i];
    }
    return result;
}

// libnx usbhs.c commands 5/7 with a finite wait. The ONLY request is
// standard device-to-host GET_DESCRIPTOR(Configuration 0). No strings.
static Result fetchConfig(UsbHsClientIfSession *s,u16 bytes) {
    if (bytes<9 || bytes>sizeof(cache) || timeout) return Skipped;
    const struct { u8 request_type,request; u16 value,index,length; u64 buffer; }
        req={0x80,6,0x0200,0,bytes,(u64)cache};
    memset(cache,0,sizeof(cache));
    armDCacheFlush(cache,sizeof(cache));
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
    if (r.res || r.transferredSize!=bytes) return r.res?r.res:Skipped;
    armDCacheFlush(cache,sizeof(cache));
    return 0;
}

static void inspect(UsbHsClientIfSession *s,unsigned num) {
    UsbHsInterfaceInfo info={0};
    Result rc=usbHsIfGetInterface(s,&info);
    struct usb_interface_descriptor it=info.interface_desc;
    recordLab("idle interface=%u rc=%08X alt=%u class=%u subclass=%u protocol=%u",num,rc,
              it.bAlternateSetting,it.bInterfaceClass,it.bInterfaceSubClass,it.bInterfaceProtocol);
    if (rc || it.bInterfaceNumber!=num || it.bAlternateSetting || it.bInterfaceClass!=1 ||
        it.bInterfaceSubClass!=2 || it.bInterfaceProtocol!=32 || !foreground()) return;
    const u16 size=s->inf.config_desc.wTotalLength;
    rc=fetchConfig(s,size);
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

int main(void) {
    padConfigureInput(8,HidNpadStyleSet_NpadStandard);
    PadState pad;padInitializeAny(&pad);
    consoleInit(NULL);
    openLog();
    host_rc=usbHsInitialize();
    recordLab("start formats=0.2.0 host=%08X",host_rc);
    AudioCheck audio={.active="Unknown",.output="Unknown",.test="Press Y"};
    uint64_t next=0;
    while (running) {
        if (!foreground()) { svcSleepThread(100000000);continue; }
        padUpdate(&pad);
        u64 down=padGetButtonsDown(&pad);
        if (down&(HidNpadButton_Plus|HidNpadButton_Minus)) break;
        if (down&HidNpadButton_A) scan();
        if (!foreground()) continue;
        if (!timeout && (down&HidNpadButton_Y)) audio=checkAudio(1);
        if (labNow()>=next || down) {
            bool ready=live();
            recordLab("status ready=%d stage=%u mode=%u match=%u role=%u battery=%u",ready,
                      last.stage,last.mode,last.match,last.role,last.battery);
            printf("\x1b[2J\x1b[1;1H\x1b[36m  STUDIO LAB        USB audio formats                  0.2.0\x1b[0m\n\n");
            printf("  Display    %-20s          Service   %s\n",ready?"Ready":"Waiting",stageName(last.stage));
            printf("  Power      %-20s          Battery   %u.%03u%%\n",
                !ready?"See service status":last.role==1?"Into Switch":"From Switch",
                last.battery/1000,last.battery%1000);
            printf("  Audio      Output %-12s    %s\n\n",audio.output,audio.test);
            printf("  Interfaces opened and released    %u\n",opened);
            printf("  Alternate settings               %u\n",alts);
            printf("  Playback endpoint entries        %u\n",outputs);
            printf("  PCM playback formats             %u\n\n",layouts);
            printf("  %s\n\n",logging?message:"Log unavailable. Inspection disabled.");
            printf("  A  Inspect audio       Y  System tone        +  Save and exit\n\n");
            printf("  No USB settings changed. Keep this app open during inspection.\n");
            consoleUpdate(NULL);
            next=labNow()+2000;
        }
        svcSleepThread(30000000);
    }
    recordLab("end");
    if (!host_rc) usbHsExit();
    if (logfile) fclose(logfile);
    consoleExit(NULL);
    return 0;
}
