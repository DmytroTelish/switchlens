// SPDX-License-Identifier: GPL-2.0-or-later
// App-local IAudioOut objects. Wire formats from switchbrew/libnx audout.c (ISC).
#include "audio.h"
#include "sound.h"

static const char *category(const char *s) {
    if (strstr(s,"Usb") || strstr(s,"USB")) return "USB";
    if (strstr(s,"Hdmi") || strstr(s,"HDMI") || strstr(s,"Tv")) return "TV";
    if (strstr(s,"Speaker") || strstr(s,"BuiltIn")) return "Internal";
    if (strstr(s,"Headphone")) return "Headphones";
    if (strstr(s,"Bluetooth")) return "Bluetooth";
    if (!strcmp(s,"DeviceOut")) return "Default";
    return s[0]?"Other":"Unknown";
}

static const char *inspectDevice(AudioDeviceName *d,Result rc,const char *which) {
    d->name[sizeof(d->name)-1]=0;
    const char *name=rc?"Unavailable":category(d->name);
    float volume=0;
    Result vol=rc?Skipped:auddevGetAudioDeviceOutputVolume(d,&volume);
    recordLab("device %s rc=%08X kind=%s volume_rc=%08X level=%.3f",which,rc,name,vol,(double)volume);
    return name;
}

static void devices(AudioCheck *a) {
    Result rc=auddevInitialize();
    if (rc) { recordLab("auddev init=%08X",rc);return; }
    AudioDeviceName active={0},output={0},all[12]={0};
    rc=auddevGetActiveAudioDeviceName(&active);
    a->active=inspectDevice(&active,rc,"active");
    rc=serviceDispatch(auddevGetServiceSession(),13,
        .buffer_attrs={SfBufferAttr_HipcMapAlias|SfBufferAttr_Out},
        .buffers={{&output,sizeof(output)}});
    a->output=inspectDevice(&output,rc,"output");
    s32 n=0;
    rc=auddevListAudioDeviceName(all,12,&n);
    recordLab("devices rc=%08X n=%d",rc,(int)n);
    if (!rc && n<=12) for (s32 i=0;i<n;i++) inspectDevice(&all[i],0,"listed");
    auddevExit();
}

// Keep both descriptor and samples alive through stop and service close.
static int16_t pcm[24576*2] __attribute__((aligned(4096)));
static AudioOutBuffer buffer;
static Result pulse(Service *manager,const char name[256],bool usb) {
    char chosen[256]={0};
    const struct { u32 rate,channels; u64 user; } in={48000,2u<<16,appletGetAppletResourceUserId()};
    struct { u32 rate,channels,format,state; } out={0};
    Service stream={0};
    Result rc=serviceDispatchInOut(manager,3,in,out,
        .buffer_attrs={SfBufferAttr_In|SfBufferAttr_HipcAutoSelect,SfBufferAttr_Out|SfBufferAttr_HipcAutoSelect},
        .buffers={{name,256},{chosen,256}},.in_send_pid=true,
        .in_num_handles=1,.in_handles={CUR_PROCESS_HANDLE},
        .out_num_objects=1,.out_objects=&stream);
    chosen[255]=0;
    recordLab("open usb=%d rc=%08X actual=%s rate=%u channels=%u fmt=%u",
              usb,rc,category(chosen),out.rate,out.channels,out.format);
    if (rc) return rc;
    if (out.rate!=48000 || out.channels!=2 || out.format!=PcmFormat_Int16 ||
        (usb && strcmp(name,chosen))) { serviceClose(&stream); return Skipped; }
    makeTone(pcm);
    buffer=(AudioOutBuffer){.buffer=pcm,.buffer_size=sizeof(pcm),.data_size=ToneFrames*4};
    u64 token=(u64)&buffer,played=0;
    float volume=0;
    Result vol=serviceDispatchOut(&stream,13,volume);
    rc=serviceDispatch(&stream,1);
    if (!rc) rc=serviceDispatchIn(&stream,7,token,
        .buffer_attrs={SfBufferAttr_HipcAutoSelect|SfBufferAttr_In},
        .buffers={{&buffer,sizeof(buffer)}});
    bool released=false;
    uint64_t end=labNow()+1250;
    while (!rc && labNow()<end && appletGetFocusState()==AppletFocusState_InFocus) {
        u32 n=0;
        u64 got=0;
        rc=serviceDispatchOut(&stream,8,n,
            .buffer_attrs={SfBufferAttr_HipcAutoSelect|SfBufferAttr_Out},
            .buffers={{&got,sizeof(got)}});
        if (!rc && n==1 && got==token) { released=true;break; }
        svcSleepThread(10000000);
    }
    Result counted=serviceDispatchOut(&stream,10,played);
    Result stop=serviceDispatch(&stream,2);
    serviceClose(&stream);
    recordLab("pulse usb=%d rc=%08X released=%d count_rc=%08X frames=%llu volume_rc=%08X level=%.3f stop=%08X",
        usb,rc,released,counted,(unsigned long long)played,vol,(double)volume,stop);
    return rc?rc:!released?Skipped:stop;
}

AudioCheck checkAudio(unsigned tone) {
    AudioCheck a={.active="Unavailable",.output="Unavailable",.test="No tone requested",.rc=Skipped};
    devices(&a);
    Service manager={0};
    Result rc=smGetService(&manager,"audout:u");
    if (rc) { a.rc=rc; a.test="No output service";return a; }
    char names[12][256]={{0}},empty[256]={0};
    u32 count=0;
    rc=serviceDispatchOut(&manager,2,count,
        .buffer_attrs={SfBufferAttr_HipcAutoSelect|SfBufferAttr_Out},
        .buffers={{names,sizeof(names)}});
    recordLab("outputs rc=%08X count=%u",rc,count);
    const char *usb=NULL;
    if (!rc && count<=12) for (u32 i=0;i<count;i++) {
        if (!memchr(names[i],0,256)) continue;
        const char *kind=category(names[i]);
        if (!strcmp(kind,"USB")) { ++a.routes;usb=names[i]; }
        recordLab("out index=%u kind=%s",i,kind);
    }
    if (tone==2 && a.routes!=1) a.test="No unique USB AudioOut listed";
    else if (tone && appletGetFocusState()==AppletFocusState_InFocus) {
        a.rc=pulse(&manager,tone==2?usb:empty,tone==2);
        a.test=a.rc?"Tone not confirmed":tone==2?"USB buffer returned":"System buffer returned";
    }
    serviceClose(&manager);
    return a;
}
