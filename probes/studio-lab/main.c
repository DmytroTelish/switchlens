// SPDX-License-Identifier: GPL-2.0-or-later
#include <errno.h>
#include "audio.h"
#include "sound.h"
#include <fcntl.h>
#include <unistd.h>
#include <stdatomic.h>
#include <stdarg.h>

#define DIR "sdmc:/switch/StudioLab"
typedef struct {
    Sample s;
    Lab lab;
    Result bat_rc,enough_rc,cap_rc;
    PsmBatteryChargeInfoFields bat;
    bool enough;
    unsigned configs,config,streams,out,caps,raw_mv,raw_ma;
} Frame;

static Service omm,pm;
static I2cSession chip;
static Result omm_rc,pm_rc,chip_rc,host_rc,psm_rc,lock_rc;
static Lab trial;
static atomic_bool focus,press,stop,quit,finished;
static Mutex frame_lock,log_lock;
static Frame published;
static FILE *log_file;
static unsigned records,file_no;
static atomic_bool saving;
static uint32_t op_rc=Skipped,op;
static unsigned actions;

uint64_t labNow(void) { return armTicksToNs(armGetSystemTick())/1000000; }

static void openLog(void) {
    for (file_no=1;file_no<=999;file_no++) {
        char path[96];
        snprintf(path,sizeof(path),DIR "/lab-%03u.txt",file_no);
        int fd=open(path,O_CREAT|O_EXCL|O_WRONLY,0644);
        if (fd<0) { if (errno==EEXIST) continue;break; }
        log_file=fdopen(fd,"w");
        if (!log_file) close(fd);
        break;
    }
    atomic_store(&saving,log_file!=NULL);
}
void recordLab(const char *fmt,...) {
    mutexLock(&log_lock);
    if (log_file && records<5000) {
        ++records;
        fprintf(log_file,"%llu ",(unsigned long long)labNow());
        va_list ap;
        va_start(ap,fmt);
        vfprintf(log_file,fmt,ap);
        va_end(ap);
        fputc('\n',log_file);
        if (ferror(log_file) || fflush(log_file)) atomic_store(&saving,false);
    } else atomic_store(&saving,false);
    mutexUnlock(&log_lock);
}

static Result regRead(u8 reg,u8 *out,u8 n) {
    if (chip_rc) return chip_rc;
    if (!((n==2 && (reg==3 || reg==0x18)) || (n==5 && reg==0x50) ||
          (n==29 && reg==8))) return Skipped;
    const u8 list[]={0x40,1,reg,0xc1,n};
    return i2csessionExecuteCommandList(&chip,out,n,list,sizeof(list));
}
static Result mode(Port *p,u8 *policy) {
    if (omm_rc) return omm_rc;
    u8 m=0,c=0;
    Result rc=serviceDispatchOut(&omm,30,*policy);
    if (!rc) rc=serviceDispatchOut(&omm,0,m);
    if (!rc) rc=serviceDispatchOut(&omm,5,c);
    if (!rc) { p->mode=m;p->cradle=c; }
    return rc;
}
static Result readPort(Port *p) {
    if (pm_rc) return pm_rc;
    p->allow_input_power=false;
    Result rc=serviceDispatch(&pm,1,.buffer_attrs={SfBufferAttr_Out|SfBufferAttr_HipcMapAlias},
                              .buffers={{&p->power,sizeof(p->power)}});
    if (!rc) rc=serviceDispatchOut(&pm,3,p->data);
    u8 b[2]={0};
    if (!rc) rc=regRead(0x18,b,2);
    if (!rc) { p->dp=b[0]|b[1]<<8;rc=regRead(3,b,2); }
    if (!rc) p->status=b[0]|b[1]<<8;
    return rc;
}

static void inspectUSB(Frame *f,bool details) {
    static UsbHsInterface list[24];
    UsbMatch *u=&f->s.in.usb;
    if (host_rc) { u->rc=host_rc; return; }
    // Include a revision filter so the resident service retains its own filter.
    const UsbHsInterfaceFilter filter={
        .Flags=UsbHsInterfaceFilterFlags_idVendor|UsbHsInterfaceFilterFlags_idProduct|
               UsbHsInterfaceFilterFlags_bcdDevice_Max,
        .idVendor=AppleVendor,.idProduct=StudioProduct,.bcdDevice_Max=0xffff
    };
    s32 n=0;
    u->rc=usbHsQueryAllInterfaces(&filter,list,sizeof(list),&n);
    if (u->rc) return;
    if (n<0 || n>=24) { u->rc=Skipped;return; }
    for (s32 i=0;i<n;i++) {
        UsbHsInterface *d=list+i;
        if (d->device_desc.idVendor!=AppleVendor || d->device_desc.idProduct!=StudioProduct) continue;
        if (u->devices && u->id!=d->deviceID) { u->devices=2;return; }
        u->id=d->deviceID; u->devices=1; u->vendor=AppleVendor; u->product=StudioProduct;
        ++u->interfaces;
        f->configs=d->device_desc.bNumConfigurations;
        f->config=d->config_desc.bConfigurationValue;
        struct usb_interface_descriptor it=d->inf.interface_desc;
        if (it.bInterfaceClass!=1) continue;
        if (details) recordLab("interface n=%u alt=%u subclass=%u protocol=%u endpoints=%u",
            it.bInterfaceNumber,it.bAlternateSetting,it.bInterfaceSubClass,it.bInterfaceProtocol,it.bNumEndpoints);
        if (it.bInterfaceSubClass!=2) continue;
        ++f->streams;
        for (unsigned j=0;j<30;j++) {
            struct usb_endpoint_descriptor ep=j<15?d->inf.output_endpoint_descs[j]:d->inf.input_endpoint_descs[j-15];
            if (!ep.bLength) continue;
            if (outData(ep.bEndpointAddress,ep.bmAttributes,ep.wMaxPacketSize)) ++f->out;
            if (details) recordLab("ep interface=%u addr=%02X attrs=%02X max=%u interval=%u",
                it.bInterfaceNumber,ep.bEndpointAddress,ep.bmAttributes,ep.wMaxPacketSize,ep.bInterval);
        }
    }
}
static void sample(Frame *f,bool details) {
    memset(f,0,sizeof(*f));
    Input *in=&f->s.in;
    Status *o=&f->s.owner;
    FILE *fp=fopen(STATUS_PATH,"rb");
    if (fp) {
        if (fread(o,1,sizeof(*o),fp)!=sizeof(*o)) o->magic=0;
        fclose(fp);
        o->message[sizeof(o->message)-1]=0;
    }
    in->enabled=!lock_rc && atomic_load(&saving) && option(ENABLE_PATH)==1 &&
        hosversionAtLeast(23,0,0) && !hosversionAtLeast(24,0,0);
    in->policy=255;
    in->policy_rc=mode(&in->port,&in->policy);
    in->port.rc=readPort(&in->port);
    if (!in->port.rc && in->port.data==1) inspectUSB(f,details);
    else in->usb.rc=Skipped;
}
static void health(Frame *f,bool details) {
    f->bat_rc=psm_rc?psm_rc:psmGetBatteryChargeInfoFields(&f->bat);
    f->enough_rc=psm_rc?psm_rc:psmIsEnoughPowerSupplied(&f->enough);
    Port *p=&f->s.in.port;
    f->raw_mv=p->power.voltage;
    f->raw_ma=p->power.current;
    f->cap_rc=Skipped;
    if (!p->rc && p->power.power==1 && p->power.charger==1 && (p->status&0x3483)==0x0480) {
        u8 v[29]={0};
        f->cap_rc=regRead(8,v,sizeof(v));
        if (!f->cap_rc && valid_caps(v)) {
            f->caps=v[0]/4;
            uint32_t offers[7]={0};
            for (unsigned i=0;i<f->caps;i++) {
                offers[i]=le32(v+1+i*4);
                if (details) recordLab("offer position=%u pdo=%08X",i+1,offers[i]);
            }
            Supply ps={.count=f->caps,.role=f->bat.usb_power_role,.type=f->bat.usb_charger_type,
                .input=f->bat.input_current_limit,.mv=f->bat.charger_input_voltage_limit,
                .ma=f->bat.charger_input_current_limit,.enough=f->enough};
            if (!f->bat_rc && !f->enough_rc) qualifyInput(p,&ps,offers);
        }
    }
}
static bool active(void) { return atomic_load(&focus) && !atomic_load(&stop) && !atomic_load(&quit); }
static bool allowed(LinkAction a) {
    return commandAllowed(a,atomic_load(&focus),atomic_load(&stop),atomic_load(&quit));
}
static bool fresh(Frame *f,LinkAction action) {
    sample(f,false);
    health(f,false);
    return allowed(action) && mayWrite(&trial,&f->s,labNow());
}
uint32_t linkPerform(LinkAction a,uint8_t b[5],uint8_t pin) {
    static const u8 enter[]={5,0x31,0x31},pins[]={0x60,4,6,4,0,0},
                    configure[]={5,0x36,0x36},leave[]={5,0x3b,0x3b};
    Frame f;
    op=a; ++actions;
    if (!fresh(&f,a) || !linkCanAct(&trial.link,&f.s.in.port,a,pin)) {
        trial.link.interrupted=true;return op_rc=Skipped;
    }
    const u8 *bytes=NULL;
    size_t size=3;
    switch (a) {
        case ReadBefore: case ReadCaps: case ConfirmCaps: return op_rc=regRead(0x50,b,5);
        case Enter: bytes=enter;break;
        case SetPins: if (pin!=4) return op_rc=Skipped;
                      bytes=pins;size=sizeof(pins);break;
        case Configure: if (pin!=4) return op_rc=Skipped;
                        bytes=configure;break;
        case ExitDP: bytes=leave;break;
        default: return op_rc=Skipped;
    }
    if (!allowed(a) || !actionFresh(trial.last,labNow())) return op_rc=Skipped;
    return op_rc=i2csessionSendAuto(&chip,bytes,size,I2cTransactionOption_All);
}
typedef struct {
    atomic_bool done;
    u8 value;
    Result rc;
    uint64_t deadline;
} Request;

static void dispatchPolicy(void *context) {
    Request *r=context;
    if (!r->value || (active() && labNow()<=r->deadline))
        r->rc=serviceDispatchIn(&omm,10,r->value);
    atomic_store(&r->done,true);
}

uint32_t setLabPolicy(unsigned value) {
    u8 v=value;
    if (value==2) {
        Frame f;
        if (!fresh(&f,NoAction) || trial.link.pin!=4 || !trial.link.ready_seen ||
            (f.s.in.port.dp&0x8080)!=0x8080 || (f.s.in.port.status&0x2070)) return Skipped;
    } else {
        Port p={0};
        u8 before=255;
        if (value || !trial.owned) return Skipped;
        if (mode(&p,&before)) {
            if (before!=255 && before!=2) { trial.owned=false;trial.link.interrupted=true; }
            return Skipped;
        }
        if (before!=2 || p.cradle) {
            trial.owned=false;trial.link.interrupted=true;
            return Skipped;
        }
    }
    Request request={.value=v,.rc=Skipped,.deadline=trial.last+500};
    Thread worker;
    Result rc=threadCreate(&worker,dispatchPolicy,&request,NULL,0x4000,0x2c,-2);
    if (!rc) {
        rc=threadStart(&worker);
        if (!rc) {
            // No concurrent use of omm. Monitor only the port and USB identity.
            do {
                Frame f={0};
                f.s.in.port.rc=readPort(&f.s.in.port);
                if (!f.s.in.port.rc && f.s.in.port.data==1) inspectUSB(&f,false);
                health(&f,false);
                monitorSample(&trial,&f.s.in,labNow(),atomic_load(&focus));
                if (atomic_load(&request.done)) break;
                svcSleepThread(40000000);
            } while (true);
            threadWaitForExit(&worker);
        }
        threadClose(&worker);
    }
    if (rc && !value) {
        trial.link.interrupted=true;
        dispatchPolicy(&request);
    }
    return request.rc;
}

static void describe(const Frame *f) {
    const Port *p=&f->s.in.port;
    const UsbMatch *u=&f->s.in.usb;
    const PsmBatteryChargeInfoFields *b=&f->bat;
    recordLab("port state=%u boot=%u rc=%08X status=%04X dp=%04X role=%u data=%u charger=%u mv=%u ma=%u pdo=%08X rdo=%08X policy_rc=%08X policy=%u mode=%u usb_rc=%08X count=%u ifaces=%u config=%u/%u streams=%u out=%u act=%u io=%08X tv=%08X auto=%08X",
        trial.state,f->s.owner.stage,p->rc,p->status,p->dp,p->power.power,p->data,p->power.charger,
        p->power.voltage,p->power.current,p->power.pdo,p->power.rdo,f->s.in.policy_rc,f->s.in.policy,p->mode,
        u->rc,u->devices,u->interfaces,f->config,f->configs,f->streams,f->out,op,op_rc,trial.tv_rc,trial.auto_rc);
    recordLab("energy rc=%08X raw=%u bit=%u batt_mv=%u usb_role=%u usb_type=%u input_ma=%u limit_mv=%u limit_ma=%u enough_rc=%08X enough=%u caps_rc=%08X caps=%u pm_mv=%u pm_ma=%u verified=%u",
        f->bat_rc,b->battery_charge_percentage,b->battery_charging,b->battery_charge_milli_voltage,
        b->usb_power_role,b->usb_charger_type,b->input_current_limit,b->charger_input_voltage_limit,
        b->charger_input_current_limit,f->enough_rc,f->enough,f->cap_rc,f->caps,f->raw_mv,f->raw_ma,p->allow_input_power);
}
static void observer(void *arg) {
    (void)arg;
    uint64_t next=0,detail=0;
    unsigned last=~0u,prev_actions=0;
    for (;;) {
        bool idle=trial.state==LabObserve || trial.state==LabDone;
        if (idle && atomic_load(&quit)) break;
        if (idle && !atomic_load(&focus)) {
            atomic_store(&press,false);
            if (trial.state==LabObserve) trial=(Lab){0};
            svcSleepThread(100000000);
            continue;
        }
        Frame f;
        bool info=labNow()>=detail;
        sample(&f,info);
        health(&f,info);
        uint64_t now=labNow();
        if (info) detail=now+6000;
        bool a=atomic_exchange(&press,false);
        bool cancelling=!active();
        stepLab(&trial,&f.s,now,a,cancelling);
        if (trial.state==LabObserve || trial.state==LabDone) atomic_store(&stop,false);
        f.lab=trial;
        mutexLock(&frame_lock);published=f;mutexUnlock(&frame_lock);
        unsigned change=(unsigned)trial.state|((unsigned)f.s.in.policy<<4)|
            (f.s.in.port.power.power<<13)|(f.s.in.port.mode<<16)|(f.s.in.usb.devices<<20);
        if (change!=last || a || prev_actions!=actions || now>=next) {
            describe(&f);last=change;prev_actions=actions;next=now+1500;
        }
        svcSleepThread(trial.state==LabLink || trial.state==LabExit ? 30000000 : 160000000);
    }
    atomic_store(&finished,true);
}
static const char *hint(const Frame *f) {
    if (!atomic_load(&saving)) return "Log unavailable. Video locked.";
    const Lab *l=&f->lab;
    const Port *p=&f->s.in.port;
    if (l->state==LabDone) return l->reason;
    if (l->state==LabReturn || l->state==LabExit) return "Checking Auto. Wait before unplugging.";
    if (l->state==LabView) return "30s input-power trial. Y tests audio. B ends early.";
    if (l->state!=LabObserve) return "Testing DisplayPort. B cancels.";
    if (p->rc) return "Port read failed. Video locked.";
    if (!(p->status&0x80)) return "Y tests handheld sound. Then plug in the display.";
    if (p->mode) return "Y tests TV audio. Sleep briefly. Keep cable in after wake.";
    if (p->power.power!=1) return "No power input. Waiting for a display connection.";
    if (l->link.phase==Armed) return "A starts the 30s input-power video test.";
    if (f->s.owner.stage!=WaitReplug) return "Waiting for the boot service to release video after wake.";
    if (p->power.charger!=1 || !p->power.pdo || !p->power.rdo)
        return "No confirmed PD contract. Video locked. Y tests audio.";
    if (!p->allow_input_power) return "Power records disagree. Video locked. Keep cable connected.";
    return "Keep cable in. Checking service and display. Wait for A.";
}
static void draw(const Frame *f,AudioCheck a) {
    const Port *p=&f->s.in.port;
    const Lab *l=&f->lab;
    uint64_t age=l->state==LabView?(labNow()-l->view)/1000:0;
    printf("\x1b[2J\x1b[1;1H\x1b[36m  STUDIO LAB       Power and audio                         0.1.1\x1b[0m\n\n");
    printf("  \x1b[33m%s\x1b[0m\n\n",hint(f));
    printf("  Display   %-15s   Video  %-10s    DP %04X\n",f->s.in.usb.devices==1?"Studio Display":"Unconfirmed",
           f->s.in.policy_rc?"Unknown":p->mode?"TV":"Handheld",p->dp);
    printf("  Power     %-15s   %u mV   %u mA limit\n",
           p->rc?"Unknown":p->power.power==1?"Into Switch":p->power.power==2?"From Switch":"Disconnected",
           p->power.voltage,p->power.current);
    if (!f->bat_rc) printf("  Battery   %u.%03u%%          Input is not proof of charging.\n",
        f->bat.battery_charge_percentage/1000,f->bat.battery_charge_percentage%1000);
    else printf("  Battery   Unavailable\n");
    printf("  Contract  %08X / %08X       Offers seen  %u\n\n",p->power.pdo,p->power.rdo,f->caps);
    printf("  USB       Config %u/%u     Streams %u    OUT endpoints %u\n",f->config,f->configs,f->streams,f->out);
    printf("  Audio     Device %-12s   Output %-12s\n",a.active,a.output);
    printf("  AudioOut  USB names %u         %s\n",a.routes,a.test);
    printf("  Y  Quiet system tone      X  Listed USB tone only\n\n");
    printf("  Boot service    %-19s  Trial  %u",stageName(f->s.owner.stage),l->state);
    if (l->state==LabView) printf("    %us left",age>=30?0:30-(unsigned)age);
    printf("\n  TV %08X    Auto %08X      USB %08X\n",l->tv_rc,l->auto_rc,f->s.in.usb.rc);
    printf("  %s  lab-%03u.txt\n\n",atomic_load(&saving)?"Recording":"Log error",file_no);
    printf("  A  Only when offered    B  Cancel trial     +  Finish and exit\n");
    printf("  During the 30s trial avoid HOME and sleep. Unplug when done.\n");
    consoleUpdate(NULL);
}

int main(void) {
    padConfigureInput(8,HidNpadStyleSet_NpadStandard);
    PadState pad;padInitializeAny(&pad);
    consoleInit(NULL);
    openLog();
    lock_rc=appletLockExit();
    pm_rc=smGetService(&pm,"usb:pm");
    omm_rc=smGetService(&omm,"omm");
    Result bus=i2cInitialize();
    chip_rc=bus?bus:i2cOpenSession(&chip,I2cDevice_Bm92t30mwv);
    host_rc=usbHsInitialize();psm_rc=psmInitialize();
    recordLab("start v=0.1.1 lock=%08X pm=%08X omm=%08X chip=%08X host=%08X psm=%08X",
              lock_rc,pm_rc,omm_rc,chip_rc,host_rc,psm_rc);
    Thread worker;
    Result rc=threadCreate(&worker,observer,NULL,NULL,0x10000,0x2c,-2);
    if (!rc) {
        rc=threadStart(&worker);
        AudioCheck a={.active="Pending",.output="Pending",.test="Press Y"};
        uint64_t refresh=0;
        unsigned prior=~0u;
        while (!rc && !atomic_load(&finished)) {
            bool open=appletMainLoop();
            bool visible=open && appletGetFocusState()==AppletFocusState_InFocus;
            atomic_store(&focus,visible);
            padUpdate(&pad);
            u64 down=visible?padGetButtonsDown(&pad):0;
            if (!open || (down&(HidNpadButton_Plus|HidNpadButton_Minus))) atomic_store(&quit,true);
            if (down&HidNpadButton_B) atomic_store(&stop,true);
            Frame f;
            mutexLock(&frame_lock);f=published;mutexUnlock(&frame_lock);
            if (visible && !atomic_load(&quit)) {
                if ((down&HidNpadButton_A) && f.lab.state==LabObserve && f.lab.link.phase==Armed)
                    atomic_store(&press,true);
                bool listen=f.lab.state==LabObserve || f.lab.state==LabView || f.lab.state==LabDone;
                unsigned tone=(down&HidNpadButton_Y)?1:(down&HidNpadButton_X)?2:0;
                unsigned change=f.s.in.port.mode|(f.s.in.usb.devices<<4)|(f.s.in.port.power.power<<8);
                if (listen && (change!=prior || tone) && !(down&HidNpadButton_A)) {
                    if (tone==2 && f.s.in.usb.devices!=1) tone=0;
                    a=checkAudio(tone);
                    prior=change;
                }
                if (labNow()>=refresh || down) { draw(&f,a);refresh=labNow()+300; }
            }
            svcSleepThread(30000000);
        }
        if (!rc) threadWaitForExit(&worker);
        threadClose(&worker);
    }
    recordLab("closed worker=%08X",rc);
    if (log_file) fclose(log_file);
    if (!psm_rc) psmExit();
    if (!host_rc) usbHsExit();
    if (!chip_rc) i2csessionClose(&chip);
    if (!bus) i2cExit();
    if (!pm_rc) serviceClose(&pm);
    if (!omm_rc) serviceClose(&omm);
    consoleExit(NULL);
    if (!lock_rc) appletUnlockExit();
    return 0;
}
