// SPDX-License-Identifier: GPL-2.0-or-later
// Atmosphere foreground-independent Studio Display service.
#include <switch.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include "shared.h"
#include "power.h"
#include "startup.h"
#include "contract.h"

u32 __nx_applet_type=AppletType_None;
u32 __nx_fs_num_sessions=1;
static unsigned char heap[256*1024] __attribute__((aligned(16)));
void __libnx_initheap(void) {
    extern char *fake_heap_start;
    extern char *fake_heap_end;
    fake_heap_start=(char*)heap;
    fake_heap_end=fake_heap_start+sizeof(heap);
}
static Result startup;
void __appInit(void) {
    startup=smInitialize();
    if (startup) return;
    startup=setsysInitialize();
    if (startup) return;
    SetSysFirmwareVersion version;
    startup=setsysGetFirmwareVersion(&version);
    if (!startup) hosversionSet(MAKEHOSVERSION(version.major,version.minor,version.micro));
    // Keep set:sys available for read-only sleep setting samples.
    if (startup) return;
    startup=fsInitialize();
    if (!startup && fsdevMountSdmc()) startup=Skipped;
}
void __appExit(void) {}

static uint64_t nowMs(void) { return armTicksToNs(armGetSystemTick())/1000000; }
static void delay(unsigned ms) { svcSleepThread((uint64_t)ms*1000000); }
static Service omm,pm;
static I2cSession chip;
static PscPmModule psc;
static Thread listener;
static atomic_bool quiet,sleep_requested;
static atomic_uint generation;
static unsigned current_generation;
static Engine engine;
static Input in;
static Status status;
static Result battery_init;
static uint32_t last_io;
static bool suspended(void) {
    return atomic_load(&quiet) || atomic_load(&generation)!=current_generation;
}

#include "wake_log.h"

// No file, OMM or USB calls in the PSC thread. A long display transition
// must never prevent an acknowledgement.
static uint32_t getRequest(unsigned *value) {
    PscPmState state;
    Result rc=pscPmModuleGetRequest(&psc,&state,&request_flags);
    if (!rc) *value=(unsigned)state;
    return rc;
}
static uint32_t acknowledge(unsigned state) {
    return pscPmModuleAcknowledge(&psc,(PscPmState)state);
}
static void powerEvents(void *arg) {
    (void)arg;
    for (;;) {
        unsigned state=0;
        Result rc=eventWait(&psc.event,UINT64_MAX);
        atomic_store(&quiet,true);
        unsigned gen=atomic_fetch_add(&generation,1)+1;
        uint64_t received=nowMs();
        request_flags=0;
        if (!rc) rc=servicePowerRequest(getRequest,acknowledge,delay,&state);
        tracePush(&power_log,(TraceRow){received,gen,"psc",rc,state,request_flags,
                  (unsigned)(nowMs()-received),0});
        if (rc) {
            // Stop participating if the session has failed. Never wait on a
            // cleared event with an unacknowledged request still pending.
            pscPmModuleFinalize(&psc);
            pscPmModuleClose(&psc);
            return;
        }
        if (state==PscPmState_ReadySleep || state==PscPmState_ReadySleepCritical)
            atomic_store(&sleep_requested,true);
        if (state==PscPmState_Awake) atomic_store(&quiet,false);
    }
}

static Result startListener(void) {
    Result rc=pscmGetPmModule(&psc,(PscPmModuleId)126,NULL,0,true);
    if (rc) return rc;
    rc=threadCreate(&listener,powerEvents,NULL,NULL,0x4000,28,-2);
    if (!rc) {
        rc=threadStart(&listener);
        if (rc) threadClose(&listener);
    }
    if (rc) {
        pscPmModuleFinalize(&psc);
        eventClose(&psc.event);
        pscPmModuleClose(&psc);
    }
    return rc;
}

static Result openPart(BootPart part) {
    switch (part) {
        case BootPsc:      return pscmInitialize();
        case BootListener: return startListener();
        case BootMode:     return smGetService(&omm,"omm");
        case BootUsbPower: return smGetService(&pm,"usb:pm");
        case BootUsbHost:  return usbHsInitialize();
        case BootI2c:      return i2cInitialize();
        case BootChip:     return i2cOpenSession(&chip,I2cDevice_Bm92t30mwv);
        case BootBattery:  return battery_init=psmInitialize();
        case BootClock:    return time_rc=timeInitialize();
        case BootWake:     return wake_rc=spsmInitialize();
        default:           return Skipped;
    }
}

static Result mode(Port *p,uint8_t *policy) {
    uint8_t m=0,c=0;
    Result rc=serviceDispatchOut(&omm,30,*policy);
    if (!rc) observePolicy(&engine,*policy,false);
    if (!rc && !suspended()) rc=serviceDispatchOut(&omm,0,m);
    if (!rc && !suspended()) rc=serviceDispatchOut(&omm,5,c);
    if (suspended()) return Skipped;
    if (!rc) { p->mode=m; p->cradle=c; observePolicy(&engine,*policy,c); }
    return rc;
}

static Result readReg(uint8_t reg,uint8_t *data,uint8_t n) {
    if (suspended() || !((n==2 && (reg==3 || reg==0x18)) ||
        (n==5 && (reg==0x50 || reg==0x28 || reg==0x2b)) || (n==29 && reg==8))) return Skipped;
    const uint8_t list[]={0x40,1,reg,0xc1,n};
    return i2csessionExecuteCommandList(&chip,data,n,list,sizeof(list));
}

static Result portState(Port *p) {
    if (suspended()) return Skipped;
    p->allow_input_power=false;
    Result rc=serviceDispatch(&pm,1,
        .buffer_attrs={SfBufferAttr_Out|SfBufferAttr_HipcMapAlias},
        .buffers={{&p->power,sizeof(p->power)}});
    if (!rc && !suspended()) rc=serviceDispatchOut(&pm,3,p->data);
    uint8_t b[2]={0};
    if (!rc) rc=readReg(0x18,b,2);
    if (!rc) {
        p->dp=b[0]|b[1]<<8;
        rc=readReg(3,b,2);
        if (!rc) p->status=b[0]|b[1]<<8;
    }
    // This is observation only. Never request a power role or contract.
    // Restrict the extra reads to an input-powered, attached data host.
    if (!rc && !suspended() && !battery_init && p->data==1 && readOffers(p)) {
        PsmBatteryChargeInfoFields fields={0};
        bool enough=false;
        u8 bytes[29]={0};
        if (!psmGetBatteryChargeInfoFields(&fields) && !suspended() &&
            !psmIsEnoughPowerSupplied(&enough) && !suspended() &&
            !readReg(8,bytes,sizeof(bytes)) && valid_caps(bytes)) {
            Supply ps={.count=bytes[0]/4,.role=fields.usb_power_role,.type=fields.usb_charger_type,
                .input=fields.input_current_limit,.mv=fields.charger_input_voltage_limit,
                .ma=fields.charger_input_current_limit,.enough=enough};
            uint32_t offers[7]={0};
            for (unsigned i=0;i<ps.count;i++) offers[i]=le32(bytes+1+4*i);
            qualifyInput(p,&ps,offers);
        }
    }
    return rc;
}

static UsbMatch identify(void) {
    static UsbHsInterface dev[24];
    const UsbHsInterfaceFilter filter={
        .Flags=UsbHsInterfaceFilterFlags_idVendor|UsbHsInterfaceFilterFlags_idProduct,
        .idVendor=AppleVendor,.idProduct=StudioProduct
    };
    UsbMatch u={0};
    s32 n=0;
    if (suspended()) { u.rc=Skipped; return u; }
    u.rc=usbHsQueryAllInterfaces(&filter,dev,sizeof(dev),&n);
    if (u.rc) return u;
    if (n<0 || n>=(s32)(sizeof(dev)/sizeof(dev[0]))) { u.rc=Skipped; return u; }
    for (s32 i=0;i<n;i++) {
        const UsbHsInterface *d=dev+i;
        if (d->device_desc.idVendor!=AppleVendor || d->device_desc.idProduct!=StudioProduct)
            continue;
        if (u.devices && u.id!=d->deviceID) { u.devices=2; break; }
        u.id=d->deviceID;
        u.vendor=AppleVendor;
        u.product=StudioProduct;
        u.devices=1;
        ++u.interfaces;
        const struct usb_interface_descriptor *it=&d->inf.interface_desc;
        if (it->bInterfaceClass==1 && it->bInterfaceSubClass==2) {
            u.audio=true;
            u.protocol=it->bInterfaceProtocol;
        }
    }
    return u;
}

#include "preflight.h"

static const u8 stop_dp[]={5,0x3b,0x3b};

static uint32_t perform(LinkAction a,uint8_t b[5],uint8_t pin) {
    Port p={0};
    if (!fresh(&p) || !linkCanAct(&engine.link,&p,a,pin) || suspended()) {
        engine.link.interrupted=true;
        return last_io=Skipped;
    }
    static const u8 enter[]={5,0x31,0x31}, start[]={5,0x36,0x36};
    static const u8 pins[]={0x60,4,6,4,0,0};
    switch (a) {
        case ReadBefore: case ReadCaps: case ConfirmCaps: return last_io=readReg(0x50,b,5);
        case Enter: return last_io=i2csessionSendAuto(&chip,enter,sizeof(enter),I2cTransactionOption_All);
        case SetPins:
            if (pin!=4) return last_io=Skipped;
            return last_io=i2csessionSendAuto(&chip,pins,sizeof(pins),I2cTransactionOption_All);
        case Configure: return last_io=i2csessionSendAuto(&chip,start,sizeof(start),I2cTransactionOption_All);
        case ExitDP: return last_io=i2csessionSendAuto(&chip,stop_dp,sizeof(stop_dp),I2cTransactionOption_All);
        default: return last_io=Skipped;
    }
}

uint32_t linkPerform(LinkAction a,uint8_t b[5],uint8_t pin) {
    uint32_t rc=perform(a,b,pin);
    recordWakeEvent("dp_action",rc,a,pin,engine.link.retain_tv,engine.link.phase);
    return rc;
}

uint32_t studioPolicy(uint8_t value) {
    if (suspended()) return Skipped;
    Port p={0};
    if (engine.refresh!=NoRefresh) {
        if (option(ENABLE_PATH)!=1 || !freshRefresh(value)) return Skipped;
    } else if (value==2) {
        if (!freshTV()) return Skipped;
    } else {
        uint8_t before=255;
        if (value!=0 || !engine.owned || mode(&p,&before) || before!=2 || p.cradle)
            return Skipped;
    }
    if (suspended()) return Skipped;
    recordWakeEvent("policy_request",0,value,engine.stage,engine.owned,engine.refresh);
    Result rc=suspended()?Skipped:serviceDispatchIn(&omm,10,value);
    recordWakeEvent("policy_result",rc,value,engine.stage,engine.owned,engine.refresh);
    return rc;
}

uint32_t studioRoute(uint8_t target) {
    // Video isolation build. No audio client, queries or route changes.
    (void)target;
    return Skipped;
}

#include "sink_log.h"

static void health(void) {
    PsmBatteryChargeInfoFields charge={0};
    status.battery_rc=battery_init?battery_init:psmGetBatteryChargeInfoFields(&charge);
    in.power_valid=!status.battery_rc;
    in.battery=charge.battery_charge_percentage;
    in.charging=charge.battery_charging;
    recordSink(status.battery_rc,&(Supply){.role=charge.usb_power_role,.type=charge.usb_charger_type,
        .mv=charge.charger_input_voltage_limit,.input=charge.input_current_limit});
    status.volume=status.mute=0;
    status.audio_info_rc=Skipped;
    struct { u32 x,y; } size={0};
    if (in.port.mode && !suspended() && !serviceDispatchOut(&omm,50,size)) {
        status.width=size.x; status.height=size.y;
    } else status.width=status.height=0;
}

static void update(void) {
    if (suspended()) return;
    in.port=(Port){0};
    in.policy=255;
    in.policy_rc=mode(&in.port,&in.policy);
    in.port.rc=portState(&in.port);
    if (!in.port.rc && in.policy_rc) in.port.rc=in.policy_rc;
    in.usb=(UsbMatch){0};
    if (!in.port.rc && in.port.data==1 && (in.port.status&0x80))
        in.usb=identify();
}

static const char *message(void) {
    if (trace_error) return "Wake trace unavailable";
    if (status.init_rc) return "Check the service startup code";
    if (!in.enabled && !engine.owned) return "Automatic switching disabled";
    if (in.policy_rc) return "TV policy unavailable";
    if (in.port.rc) return "USB-C status unavailable";
    if (engine.stage==Playing && in.port.allow_input_power) return "TV with verified power input";
    if (engine.stage==WatchingPort) {
        if (engine.wake_until) return engine.source_wake ?
            "Confirming display on Switch power" : "Confirming powered display after wake";
        if (engine.link.phase==NeedUnplug) return "Unplug USB-C for one second";
        if (!in.enabled) return "Disabled";
        if (!(in.port.status&0x80)) return "Ready for the Studio Display";
        if (in.port.data!=1) return "No USB host yet. Replug if needed.";
        if (in.usb.rc) return "Cannot read USB interfaces";
        if (!displayMatch(&in)) return "Studio Display USB ID not found";
        if (in.policy) return "Waiting for automatic TV policy";
        if (!initialStatus(&engine,&in.port)) return "Port status blocked. Unplug for 3 seconds.";
        return linkGuard(&in.port) ? linkGuard(&in.port) : "Checking display identity";
    }
    return engine.reason ? engine.reason : "Starting";
}

static void publish(bool log_event) {
    if (suspended()) return;
    status.magic=STUDIO_MAGIC;
    status.tick=nowMs();
    status.stage=engine.stage;
    status.elapsed=engine.played;
    status.usb_rc=in.usb.rc;
    status.policy_rc=in.policy_rc;
    status.power_rc=in.port.rc;
    status.audio_rc=in.audio_rc;
    status.status=in.port.status;
    status.dp=in.port.dp;
    status.role=in.port.power.power;
    status.data=in.port.data;
    status.interfaces=in.usb.interfaces;
    status.protocol=in.usb.protocol;
    status.policy=in.policy;
    status.mode=in.port.mode;
    status.battery=in.battery;
    status.charging=in.charging;
    status.gain=engine.trend.net_gain && engine.stage==Playing && in.power_valid &&
                in.charging && !in.port.rc && in.port.power.power==1;
    status.route=in.audio;
    status.tv_rc=engine.tv_rc;
    status.restore_rc=engine.restore_rc;
    status.audio_set_rc=engine.audio_set_rc;
    status.match=displayMatch(&in);
    status.stream=in.usb.audio;
    snprintf(status.message,sizeof(status.message),"%s",message());
    FILE *f=fopen(STATUS_PATH,"wb");
    if (f) { fwrite(&status,1,sizeof(status),f); fclose(f); }
    if (!log_event || suspended()) return;
    struct stat st;
    if (stat(CSV_PATH,&st)==0 && st.st_size>=262144) {
        remove(PREVIOUS_PATH);
        if (rename(CSV_PATH,PREVIOUS_PATH)) return;
    }
    f=fopen(CSV_PATH,"ab");
    if (!f) return;
    if (fseek(f,0,SEEK_END)==0 && ftell(f)==0)
        fputs("ms,stage,played_ms,enabled,start_rc,port_rc,usb_rc,policy_rc,s1,dp,match,interfaces,"
              "stream,protocol,role,data,mv,ma,policy,mode,width,height,pin,io_rc,tv_rc,restore_rc,"
              "audio_rc,route,route_rc,info_rc,mute,volume,battery_rc,battery,charging,gain,message\n",f);
    fprintf(f,"%llu,%u,%llu,%d,%08X,%08X,%08X,%08X,%04X,%04X,%u,%u,%u,%u,%u,%u,"
              "%u,%u,%u,%u,%u,%u,%u,%08X,%08X,%08X,%08X,%u,%08X,%08X,%u,%u,"
              "%08X,%u,%u,%u,\"%s\"\n",
        (unsigned long long)status.tick,status.stage,(unsigned long long)status.elapsed,
        in.enabled,status.init_rc,status.power_rc,status.usb_rc,status.policy_rc,status.status,
        status.dp,status.match,status.interfaces,status.stream,status.protocol,status.role,
        status.data,in.port.power.voltage,in.port.power.current,status.policy,status.mode,
        status.width,status.height,engine.link.pin,last_io,status.tv_rc,status.restore_rc,
        status.audio_rc,status.route,status.audio_set_rc,status.audio_info_rc,status.mute,
        status.volume,status.battery_rc,status.battery,status.charging,status.gain,status.message);
    fclose(f);
}

int main(void) {
    status.battery_rc=status.audio_info_rc=in.audio_rc=in.usb.rc=in.port.rc=in.policy_rc=Skipped;
    engine.tv_rc=engine.restore_rc=engine.audio_set_rc=last_io=Skipped;
    if (startup) { for (;;) delay(60000); } // No mounted SD to report through.
    if (!hosversionAtLeast(23,0,0) || hosversionAtLeast(24,0,0)) status.init_rc=Skipped;
    BootState boot={0};
    in.preference=LeaveSystem;
    recordWakeEvent("boot_0211",status.init_rc,0,0,0,0);
    uint64_t next_config=0,next_health=0,next_publish=0,next_event=0;
    unsigned last_change=UINT32_MAX;
    bool resumed=false;
    while (true) {
        if (suspended()) {
            while (atomic_load(&quiet)) delay(100);
            current_generation=atomic_load(&generation);
            in.normal_wake=false;
            collectWake(&in.woke,&sleep_requested);
            if (discoveryAwake(&engine,in.woke,nowMs())) continue;
            in.sleeping=true;
            step(&engine,&in,nowMs());
            delay(2500);
            if (suspended()) continue;
            resumed=true;
            in.sleeping=false;
            next_config=next_health=next_publish=next_event=0;
            continue;
        }
        if (status.init_rc) {
            publish(false);
            flushTrace();
            delay(5000);
            continue;
        }
        if (boot.next!=BootReady) {
            status.init_rc=startServices(&boot,openPart,suspended,delay);
            if (status.init_rc || boot.next==BootReady)
                recordWakeEvent("services",status.init_rc,boot.next,boot.retries,time_rc,wake_rc);
            if (status.init_rc || suspended() || boot.next!=BootReady) continue;
        }
        uint64_t ms=nowMs();
        if (ms>=next_config) {
            in.enabled=option(ENABLE_PATH)==1;
            next_config=ms+1000;
        }
        recordClock(resumed);
        if (resumed && in.woke && !recordWakeReason()) continue;
        if (suspended()) continue;
        update();
        if (suspended()) continue;
        if (ms>=next_health) {
            recordSetting(resumed);
            if (suspended()) continue;
            health();
            next_health=ms+5000;
        }
        if (suspended()) continue;
        if (!engine.observed)
            recordWakeEvent("first_port",in.port.rc,in.enabled,in.port.status,in.port.dp,displayMatch(&in));
        recordPort(resumed);
        Stage from=engine.stage;
        Replug prior=engine.replug;
        Refresh before=engine.refresh;
        bool sink_wake=engine.sink_resume;
        bool empty_wake=engine.sleeping && engine.empty_before_sleep;
        unsigned prior_role=engine.link.initial_role;
        step(&engine,&in,nowMs());
        if (resumed)
            recordWakeEvent("wake_check",in.port.rc,empty_wake,engine.empty_before_sleep,
                            engine.source_wake,in.port.power.power);
        if (empty_wake)
            recordWakeEvent("empty_wake",0,in.normal_wake,engine.wake_until!=0,in.port.status,displayMatch(&in));
        if (sink_wake)
            recordWakeEvent("sink_wake",0,in.normal_wake,engine.wake_until!=0,in.port.status,displayMatch(&in));
        if (from==Playing && !resumed && prior_role==2 && engine.link.initial_role==1)
            recordWakeEvent("live_input",0,prior_role,1,in.port.power.voltage,in.port.power.current);
        if (before!=engine.refresh)
            recordWakeEvent("refresh",in.port.rc,before,engine.refresh,in.port.status,in.port.dp);
        if (prior!=engine.replug)
            recordWakeEvent("replug",in.port.rc,prior,engine.replug,in.port.status,displayMatch(&in));
        if (resumed || from!=engine.stage)
            recordWakeEvent("stage",0,from,engine.stage,engine.owned,engine.link.retain_tv);
        resumed=false;
        in.woke=false;
        if (suspended()) continue;
        unsigned change=(unsigned)engine.stage | (in.port.power.power<<4) |
          (in.port.mode<<8) | ((unsigned)in.audio<<10) | ((unsigned)displayMatch(&in)<<16) |
          (in.enabled<<17) | ((unsigned)in.charging<<18) | ((unsigned)in.port.data<<20) |
          ((unsigned)in.preference<<24);
        if (ms>=next_publish || change!=last_change) {
            bool record=change!=last_change || ms>=next_event;
            publish(record);
            if (engine.stage!=Handshaking && engine.stage!=ClearingDP) flushTrace();
            if (record) next_event=ms+(engine.stage==Playing?15000:60000);
            next_publish=ms+5000;
            last_change=change;
        }
        delay(engine.stage==Handshaking || engine.stage==ClearingDP ? 25 :
              engine.stage==WatchingPort && !in.port.data ? 250 : 100);
    }
}
