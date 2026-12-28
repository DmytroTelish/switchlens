// SPDX-License-Identifier: GPL-2.0-or-later
// Manual, single-session process. No boot flag, routing or volume service.
#include <switch.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <unistd.h>
#include "monitor_io.h"
#include "ticket.h"
#include "application.h"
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
static atomic_bool app_ready;
static ApplicationWait handoff;
static Result app_rc;
static uint64_t found_ms;
// Single writer per field. Only the main thread formats notes, after joining.
static const char *monitor_issue,*main_issue;
static Result power_ack_rc;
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
#include "output.h"
static SoundFileStats fileStats;
static bool monitorWait(unsigned ms) {
    if (atomic_load(&cancelled) || atomic_load(&done)) return false;
    svcSleepThread((int64_t)ms*1000000);
    return !atomic_load(&cancelled) && !atomic_load(&done);
}
static const char *grantIssue(void) {
    return soundStatusIssue(STOP_FILE,STATUS_PATH,ENABLE_PATH,labNow);
}
static bool live(void) {
    if (atomic_load(&cancelled)) return false;
    const char *issue=grantIssue();
    if (issue && !main_issue) main_issue=issue;
    return !issue && !atomic_load(&cancelled);
}
static bool foreground(void) {
    uint64_t last=atomic_load(&heartbeat),now=labNow();
    if (atomic_load(&cancelled)) return false;
    if (now-last<1200 && now-began<AppWaitMs+50000+sessionMs()) return true;
    if (!main_issue) main_issue=now-last>=1200 ? "heartbeat" : "session_timeout";
    return false;
}
static bool waitForApplication(void) {
    while (foreground() && !shouldDrain() && labNow()-began<AppWaitMs && !atomic_load(&app_ready))
        svcSleepThread(50000000);
    if (!foreground() || shouldDrain()) return false;
    if (atomic_load(&app_ready)) return true;
    main_issue="app_timeout";
    return false;
}
// File reads run outside both the transfer loop and the sleep listener.
static void monitor(void *unused) {
    (void)unused;
    app_rc=pmshellInitialize();
    if (app_rc) {
        monitor_issue="app_init";
        atomic_store(&cancelled,true);
        return;
    }
    const SoundFiles files={STOP_FILE,STATUS_PATH,ENABLE_PATH,SOUND_SETTINGS,labNow,monitorWait};
    while (!atomic_load(&done) && !atomic_load(&cancelled)) {
        SoundSettings settings;
        const char *issue=pollSoundFiles(&files,&fileStats,&settings);
        if (atomic_load(&cancelled) || atomic_load(&done)) break;
        if (issue) {
            monitor_issue=issue;
            if (!strcmp(issue,"stop_flag")) atomic_store(&manualStop,true);
            else atomic_store(&cancelled,true);
            break;
        }
        setMix(settings);
        u64 current=0;
        app_rc=pmshellGetApplicationProcessIdForShell(&current);
        uint64_t now=labNow();
        AppState s=sampleApplication(&handoff,now-began,app_rc,current);
        if (s==EndApp) {
            monitor_issue=handoff.issue;
            if (!strcmp(monitor_issue,"app_gone") || !strcmp(monitor_issue,"app_changed"))
                atomic_store(&manualStop,true);
            else atomic_store(&cancelled,true);
            break;
        }
        if (s==HaveApp && !atomic_load(&app_ready)) {
            found_ms=now-began;
            atomic_store(&app_ready,true);
        }
        atomic_store(&heartbeat,now);
        svcSleepThread(200000000);
    }
    pmshellExit();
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
        if (!rc) power_ack_rc=pscPmModuleAcknowledge(&listener,state);
        if (rc || power_ack_rc) {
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
    recordLab("app state=%u rc=%08X detected=%d after_ms=%llu",handoff.state,app_rc,
              (int)atomic_load(&app_ready),(unsigned long long)found_ms);
    recordLab("capture_started=%d start_tick_ms=%llu signal_timeout=%d",
              capture_started,(unsigned long long)capture_tick,signal_timeout);
    recordLab("monitor=%08X usb=%08X capture=%08X stop=%08X cancelled=%d",
              rc,host_rc,capture_rc,stop_rc,(int)atomic_load(&cancelled));
    return ok && restored && !timeout && !atomic_load(&cancelled);
}

int main(void) {
    if (init || !hosversionAtLeast(23,0,0) || hosversionAtLeast(24,0,0)) return 0;
    u64 pid=0;
    if (svcGetProcessId(&pid,CUR_PROCESS_HANDLE) || !pid) return 0;
    const uint64_t start=labNow();
    handoff.worker=pid;
    while (!takeTicket(pid,labNow(),&handoff.launcher,&playMode)) {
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
    const char banner[]="Studio Sound 0.2.2 manual session\n";
    logging=write(fd,banner,sizeof(banner)-1)==(ssize_t)(sizeof(banner)-1);
    SoundSettings settings;
    monitorSettings(SOUND_SETTINGS,&fileStats,&settings);
    setMix(settings);
    unsigned initial=atomic_load(&targetVolume);
    recordLab("mode=%s initial_level=%u initial_boost_db=%u",
              playMode ? "game" : "test",initial&255,(initial>>8)*6);
    bool ok=logging && live() && runSession();
    recordLab("level=%u changes=%u muted_ms=%u active_ms=%u read_errors=%u drain=%d",
              lastVolume,volumeChanges,mutedMs,activeMs,fileStats.settingsErrors,(int)shouldDrain());
    recordLab("status_errors=%u status_recovered=%u status_errno=%d",
              fileStats.statusErrors,fileStats.statusRecovered,fileStats.statusErrno);
    recordLab("settings_recovered=%u settings_errno=%d",fileStats.settingsRecovered,fileStats.settingsErrno);
    if (playMode) recordLab("boost_db=%u full_ms_0=%u full_ms_6=%u full_ms_12=%u full_ms_18=%u",
                            lastBoost*6,fullMs[0],fullMs[1],fullMs[2],fullMs[3]);
    recordLab("main_issue=%s monitor_issue=%s power_ack=%08X",
              main_issue ? main_issue : "none",monitor_issue ? monitor_issue : "none",power_ack_rc);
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
