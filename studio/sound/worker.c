// SPDX-License-Identifier: GPL-2.0-or-later
// Manual, single-session process. No boot flag, routing or volume service.
#include <switch.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <unistd.h>
#include "gate.h"
#include "ticket.h"
#include "capture.h"
#include "pcm.h"
#include "../../probes/studio-formats/speaker.h"

#define AUDIO_DIR "sdmc:/switch/StudioSound"
#define STOP_FILE AUDIO_DIR "/stop.flag"
u32 __nx_applet_type=AppletType_None;
u32 __nx_fs_num_sessions=2;
static unsigned char heap[256*1024] __attribute__((aligned(16)));
void __libnx_initheap(void) {
    extern char *fake_heap_start,*fake_heap_end;
    fake_heap_start=(char*)heap;
    fake_heap_end=fake_heap_start+sizeof(heap);
}
static Result init;
void __appInit(void) {
    init=smInitialize();
    if (init) return;
    init=setsysInitialize();
    if (init) return;
    SetSysFirmwareVersion v;
    init=setsysGetFirmwareVersion(&v);
    setsysExit();
    if (init) return;
    hosversionSet(MAKEHOSVERSION(v.major,v.minor,v.micro));
    init=fsInitialize();
    if (!init && fsdevMountSdmc()) init=Skipped;
}
void __appExit(void) {}

static PcmQueue q;
static atomic_bool cancelled,done,transition;
static atomic_uint_fast64_t heartbeat;
static bool logging,uncached,timeout;
static Result host_rc=Skipped;
static UsbHsInterface all[24],available[24];
static u8 page[CacheSize] __attribute__((aligned(4096)));
static u8 *cache=page;
static uint64_t labNow(void) { return armTicksToNs(armGetSystemTick())/1000000; }
static uint64_t began;
static char notes[8192];
static size_t used;
static void recordLab(const char *fmt,...) __attribute__((format(printf,1,2)));
static void recordLab(const char *fmt,...) {
    if (used+128>=sizeof(notes)) { logging=false;return; }
    used+=(size_t)snprintf(notes+used,sizeof(notes)-used,"%llu ",(unsigned long long)labNow());
    va_list ap;
    va_start(ap,fmt);
    int n=vsnprintf(notes+used,sizeof(notes)-used,fmt,ap);
    va_end(ap);
    if (n<0 || (size_t)n+2>sizeof(notes)-used) { logging=false;return; }
    used+=(size_t)n;
    notes[used++]='\n';
}
static bool live(void) {
    if (atomic_load(&cancelled)) return false;
    struct stat st;
    if (stat(STOP_FILE,&st)==0 || errno!=ENOENT) return false;
    FILE *fp=fopen(STATUS_PATH,"rb");
    Status s;
    if (!fp) return false;
    bool ok=fread(&s,1,sizeof(s),fp)==sizeof(s);
    fclose(fp);
    return ok && soundLive(&s,labNow(),option(ENABLE_PATH)) && !atomic_load(&cancelled);
}
static bool foreground(void) {
    uint64_t last=atomic_load(&heartbeat),now=labNow();
    return !atomic_load(&cancelled) && now-last<1200 && now-began<80000;
}
// File reads run outside both the transfer loop and the sleep listener.
static void monitor(void *unused) {
    (void)unused;
    while (!atomic_load(&done) && !atomic_load(&cancelled)) {
        if (!live()) {
            // The video service rewrites status.bin in place.
            svcSleepThread(20000000);
            if (!live()) { atomic_store(&cancelled,true);break; }
        }
        atomic_store(&heartbeat,labNow());
        svcSleepThread(200000000);
    }
}

static PscPmModule listener;
static void power(void *unused) {
    (void)unused;
    while (!atomic_load(&done)) {
        Result rc=eventWait(&listener.event,25000000);
        if (R_VALUE(rc)==KERNELRESULT(TimedOut)) continue;
        PscPmState state=PscPmState_Awake;
        if (!rc) rc=pscPmModuleGetRequest(&listener,&state,NULL);
        if (stopOnPower(rc,state)) {
            atomic_store(&cancelled,true);
            atomic_store(&transition,true);
        }
        if (rc || pscPmModuleAcknowledge(&listener,state)) {
            atomic_store(&cancelled,true);
            break;
        }
    }
    pscPmModuleFinalize(&listener);
    eventClose(&listener.event);
    pscPmModuleClose(&listener);
}

static bool playbackRate(unsigned rate) { return rate==48000; }
#include "../../probes/studio-formats/transport.h"
#include "trial.h"

static bool runSession(void) {
    Thread watcher,guard;
    Result rc=pscmInitialize();
    if (rc) { recordLab("psc init=%08X",rc);return false; }
    rc=pscmGetPmModule(&listener,(PscPmModuleId)125,NULL,0,true);
    if (rc) { recordLab("psc listener=%08X",rc);return false; }
    rc=threadCreate(&watcher,power,NULL,NULL,0x4000,28,-2);
    if (!rc) rc=threadStart(&watcher);
    if (rc) {
        pscPmModuleFinalize(&listener);
        eventClose(&listener.event);
        pscPmModuleClose(&listener);
        recordLab("power thread=%08X",rc);
        return false;
    }
    began=labNow();
    atomic_store(&heartbeat,began);
    rc=threadCreate(&guard,monitor,NULL,NULL,0x6000,34,-2);
    if (!rc) rc=threadStart(&guard);
    bool ok=false;
    if (!rc) {
        host_rc=usbHsInitialize();
        if (!host_rc) {
            uncached=!svcSetMemoryAttribute(cache,CacheSize,MemAttr_IsUncached,MemAttr_IsUncached);
            ok=trySound();
            usbHsExit();
        }
    }
    atomic_store(&done,true);
    if (!rc) { threadWaitForExit(&guard);threadClose(&guard); }
    threadWaitForExit(&watcher);
    threadClose(&watcher);
    pscmExit();
    recordLab("monitor=%08X usb=%08X capture=%08X stop=%08X cancelled=%d",
              rc,host_rc,capture_rc,stop_rc,(int)atomic_load(&cancelled));
    return ok && restored && !timeout && !atomic_load(&cancelled);
}

int main(void) {
    if (init || !hosversionAtLeast(23,0,0) || hosversionAtLeast(24,0,0)) return 0;
    u64 pid=0;
    if (svcGetProcessId(&pid,CUR_PROCESS_HANDLE) || !pid) return 0;
    const uint64_t start=labNow();
    while (!takeTicket(pid,labNow())) {
        if (labNow()-start>=3000) return 0;
        svcSleepThread(50000000);
    }
    int fd=-1;
    for (unsigned i=1;i<=999;i++) {
        char path[100];
        snprintf(path,sizeof(path),AUDIO_DIR "/run-%03u.txt",i);
        fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0644);
        if (fd>=0 || errno!=EEXIST) break;
    }
    if (fd<0) return 0;
    const char banner[]="Studio Sound 0.1.0 manual session\n";
    logging=write(fd,banner,sizeof(banner)-1)==(ssize_t)(sizeof(banner)-1);
    bool ok=logging && live() && runSession();
    recordLab("ok=%d step=%u hz=%u completed=%u idle=%d halted=%d frames=%u peak=%u dropped=%u silence=%u",
              ok,failed,hz,completed,restored,timeout,q.frames,q.peak,q.dropped,q.silence);
    pcmWipe(&q);
    // A failed USB request may still own a page. Never reuse it.
    if (!timeout) memset(packets,0,sizeof packets);
    if (!atomic_load(&transition)) {
        ssize_t written=write(fd,notes,used);
        if (written==(ssize_t)used) remove(STOP_FILE);
        close(fd);
    }
    return 0;
}
