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
static bool playbackRate(unsigned rate) { return rateOK(rate); }
#include "transport.h"

static bool deliver(void) {
    return streamPackets(SpeakerDuration,packetPCM,NULL);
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
