// SPDX-License-Identifier: GPL-2.0-or-later
// A temporary visual check, never resident. No persistent display settings.
#include <switch.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../studio-link/port.h"
#include "picture.h"

static Service omm;
static Result policy_rc, thread_rc=PicSkipped;
static uint8_t original=PicUnknown;
static PictureReport report;
static bool ran, quit;
static atomic_bool saw_tv;
static bool inConsole(void) { return atomic_load(&saw_tv); }
static atomic_bool cancel_request, finished;
static uint64_t allowed_until;
static char saved[80]="No log saved.";

static uint32_t readPolicy(uint8_t *v) {
    *v=PicUnknown;
    return serviceDispatchOut(&omm,30,*v);
}
static uint32_t setPolicy(uint8_t v) {
    if (v!=PicTV && v!=PicAuto) return PicSkipped;
    if (v==PicTV && (clockMs()>allowed_until || cancelled())) return PicSkipped;
    return serviceDispatchIn(&omm,10,v);
}
static void pauseMs(unsigned ms) { svcSleepThread((uint64_t)ms*1000000); }
static bool cancelled(void) { return atomic_load(&cancel_request); }
static void policyWorker(void *arg) {
    (void)arg;
    // Do not start on a stale sample if the process was suspended at launch.
    if (clockMs()>allowed_until) atomic_store(&cancel_request,true);
    report=runPicture();
    atomic_store(&finished,true);
}

static const char *actions[]={"sample","baseline","enter","caps","confirm","pins","configure","exit"};
typedef struct {
    uint64_t ms;
    Port port;
    LinkAction action;
    uint32_t rc, vdo;
    uint8_t pin;
} PictureEntry;
enum { Rows=720 };
static PictureEntry history[Rows];
static unsigned count;
static void note(const Port *p, LinkAction a, Result rc, const uint8_t *caps) {
    PictureEntry *e=&history[count++ % Rows];
    *e=(PictureEntry){clockMs()-start_ms,*p,a,rc,0,test.pin};
    if (!rc && caps && caps[0]==4) e->vdo=le32(caps+1);
}

#include "observe_picture.h"

#define DIRECTORY "sdmc:/switch/StudioPicture"
static bool saveLog(char *path, size_t size) {
    if (mkdir(DIRECTORY,0755) && errno!=EEXIST) return false;
    for (unsigned i=1; i<=999; ++i) {
        snprintf(path,size,DIRECTORY "/picture-%03u.csv",i);
        int fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0644);
        if (fd<0) { if (errno==EEXIST) continue; return false; }
        FILE *f=fdopen(fd,"w");
        if (!f) { close(fd); return false; }
        fputs("ms,action,port_rc,action_rc,status1,dp,mode,cradle,vdo,pin,policy_rc,original,"
              "thread_rc,read_rc,before,tv_rc,during_rc,during,reset_rc,tries,final_rc,after,"
              "start_ms,duration_ms,saw_tv,lead_ms,mode_ms,max_gap_ms,size_rc,word1,word2,result,cleanup\n",f);
        for (unsigned j=count>Rows?count-Rows:0; j<count; ++j) {
            PictureEntry *e=&history[j%Rows];
            Port *p=&e->port;
            fprintf(f,"%llu,%s,%08x,%08x,%04x,%04x,%u,%u,%08x,%02x,%08x,%u,"
                    "%08x,%08x,%u,%08x,%08x,%u,%08x,%u,%08x,%u,%llu,%llu,%d,%llu,%llu,%llu,%08x,%u,%u,\"%s\",\"%s\"\n",
                (unsigned long long)e->ms,actions[e->action],p->rc,e->rc,p->status,p->dp,
                p->mode,p->cradle,e->vdo,e->pin,policy_rc,original,thread_rc,
                report.initial_rc,report.before,report.tv_rc,report.during_rc,report.during,
                report.reset_rc,report.tries,report.final_rc,report.after,
                (unsigned long long)(report.start ? report.start-start_ms : 0),
                (unsigned long long)(report.end-report.start),inConsole(),
                (unsigned long long)(report.view ? report.view-report.start : 0),
                (unsigned long long)tv_observed_at,(unsigned long long)max_interval,
                display_rc,display_size.first,display_size.second,
                test.result?test.result:"No link result",test.cleanup?test.cleanup:"No exit result");
        }
        bool ok=!ferror(f);
        if (fclose(f)) ok=false;
        return ok;
    }
    return false;
}

static void showBars(unsigned seconds) {
    printf("\x1b[2J\x1b[1;1H\n\n       STUDIO PICTURE                      DIRECT DISPLAYPORT TEST\n\n");
    for (unsigned i=0;i<8;++i) {
        printf("       ");
        static const int colors[]={47,43,46,42,45,41,44,40};
        for (unsigned j=0;j<8;++j) printf("\x1b[%dm        ",colors[j]);
        printf("\x1b[0m\n");
    }
    printf("\n       WHITE   YELLOW  CYAN    GREEN   PINK    RED     BLUE    BLACK\n\n");
    printf("       Switch to display     /     Pin %c     /     %2u seconds left\n\n",
           test.pin==4?'C':'D',seconds);
    printf("       Check that the bars and countdown appear on the monitor.\n");
    printf("       Returning to handheld automatically. B ends the test early.\n");
    consoleUpdate(NULL);
}

static const char *videoStatus(void) {
    if (policy_rc || original!=PicAuto) return "No change. Requires automatic mode";
    if (!ran) return "No TV request";
    if (thread_rc) return "Could not start timer. No TV request";
    if (report.tv_rc==PicSkipped) return "Policy check blocked TV request";
    if (report.final_rc || report.after!=original) return "AUTO UNCONFIRMED. Unplug and reboot";
    if (report.tv_rc || report.during_rc || report.during!=PicTV)
        return "TV request unconfirmed. Auto verified";
    return saw_tv ? "TV mode observed. Auto verified" : "TV policy read back. Auto verified";
}

static void draw(const Port *p) {
    const char *hint;
    if (policy_rc || original!=PicAuto) hint="Policy unavailable or already set. X saves the log.";
    else switch (test.phase) {
        case NeedUnplug: hint="Start with USB-C unplugged for a second.";break;
        case WaitHost:
            hint=linkGuard(p);
            if (!hint) hint="Checking the connection...";
            break;
        case Armed: hint="Press A once to test video for 10 seconds.";break;
        case Finished: hint="Unplug now. X saves the log. Then press + to exit.";break;
        default: hint="Please wait. Keep the app open. B cancels.";break;
    }
    printf("\x1b[2J\x1b[1;1H\x1b[36m  STUDIO PICTURE     /     Direct display test        0.1.1\x1b[0m\n\n");
    printf("  Connect only the Studio Display input. No dock or hub.\n");
    printf("  The console screen may go black briefly. Avoid Home and sleep.\n\n");
    printf("\x1b[33m  %s\x1b[0m\n\n",hint);
    printf("  Port          %08X       Status %04X       DP %04X\n",p->rc,p->status,p->dp);
    printf("  Policy check  %08X       Original %u\n\n",policy_rc,original);
    printf("  Link          %s\n",test.result?test.result:"Pending");
    printf("  Video         %s\n",videoStatus());
    printf("  Disconnect    %s\n\n",test.cleanup?test.cleanup:"Pending");
    if (ran) printf("  TV request    %08X       Auto check %08X\n\n",report.tv_rc,report.final_rc);
    printf("\x1b[32m  %s\x1b[0m\n\n",saved);
    printf("  X  Save when idle            B  Cancel            + or -  Exit\n");
    consoleUpdate(NULL);
}

static bool pump(PadState *pad, u64 *down) {
    if (!appletMainLoop()) quit=true;
    bool focused=!quit && appletGetFocusState()==AppletFocusState_InFocus;
    padUpdate(pad);
    *down=focused ? padGetButtonsDown(pad) : 0;
    if (*down & (HidNpadButton_Plus|HidNpadButton_Minus)) quit=true;
    return focused && !quit;
}

static bool stillReady(const Port *p) {
    return linkAttached(&test,p) && !(p->status & 0x2070) &&
           (p->dp & 0x8080)==0x8080;
}

static void picture(PadState *pad) {
    // Hold the existing stop state while the worker owns video policy.
    // It must restore that policy even if the monitor is unplugged.
    showBars(10);
    u64 down=0;
    bool active=pump(pad,&down);
    Port p=sample();
    note(&p,NoAction,0,NULL);
    if (!linkAttached(&test,&p) || p.mode || clockMs()-start_ms-test.last_tick>500)
        test.interrupted=true;
    if (test.interrupted || !active || (down&HidNpadButton_B) || !stillReady(&p)) return;

    Thread monitor,worker;
    ran=true;
    const Port expected=p;
    thread_rc=startWorker(&monitor,monitorPort,(void*)&expected);
    if (thread_rc) return;
    allowed_until=clockMs()+300;
    while (!atomic_load(&monitor_started) && clockMs()<allowed_until) pauseMs(2);
    if (!atomic_load(&monitor_started) || cancelled()) {
        thread_rc=PicSkipped;
    } else {
        thread_rc=startWorker(&worker,policyWorker,NULL);
    }
    unsigned seconds=10;
    uint64_t first_tv=0;
    while (!thread_rc && !atomic_load(&finished)) {
        active=pump(pad,&down);
        uint32_t mode=appletGetOperationMode();
        atomic_store(&current_mode,mode);
        uint64_t now=clockMs();
        if (!active || (down&HidNpadButton_B)) atomic_store(&cancel_request,true);
        if (!cancelled() && mode==AppletOperationMode_Console && !first_tv) {
            first_tv=now;
            tv_observed_at=now-start_ms;
            atomic_store(&saw_tv,true);
            showBars(10);
            if (!atomic_load(&finished)) displayReadback();
        }
        if (!cancelled() && first_tv) {
            unsigned elapsed=(unsigned)((now-first_tv)/1000);
            if (elapsed<10 && seconds!=10-elapsed) {
                seconds=10-elapsed;
                showBars(seconds);
            }
        }
        pauseMs(40);
    }
    if (!thread_rc) joinWorker(&worker);
    // Continue independent monitoring during the return to handheld. A slow
    // applet mode event alone says nothing about physical disconnection.
    uint64_t limit=clockMs()+1500;
    do {
        pump(pad,&down);
        uint32_t mode=appletGetOperationMode();
        atomic_store(&current_mode,mode);
        if (mode==0) break;
        pauseMs(40);
    } while (clockMs()<limit);
    atomic_store(&monitor_stop,true);
    joinWorker(&monitor);
    p=sample();
    note(&p,NoAction,0,NULL);
    if (lost_observation || !linkAttached(&test,&p) || p.mode) test.interrupted=true;
    test.since=test.last_tick=clockMs()-start_ms;
}

int main(void) {
    padConfigureInput(8,HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeAny(&pad);
    consoleInit(NULL);
    Result usb=smGetService(&pm,"usb:pm");
    Result bus=i2cInitialize();
    Result session=bus ? bus : i2cOpenSession(&chip,I2cDevice_Bm92t30mwv);
    service_rc=usb ? usb : session;
    Result mgr=hosversionAtLeast(23,0,0) ? smGetService(&omm,"omm") : PicSkipped;
    Result lock=appletLockExit();
    policy_rc=mgr ? mgr : lock ? lock : readPolicy(&original);
    report=(PictureReport){.before=PicUnknown,.during=PicUnknown,.after=PicUnknown,
        .initial_rc=PicSkipped,.tv_rc=PicSkipped,.during_rc=PicSkipped,
        .reset_rc=PicSkipped,.final_rc=PicSkipped};
    start_ms=clockMs();
    uint64_t redraw=0;
    for (;;) {
        u64 down=0;
        bool focused=pump(&pad,&down);
        bool active=test.phase>Armed && test.phase<Finished;
        if (quit && !active) break;
        if (!focused && !active) {
            if (test.phase!=Finished) test=(LinkTest){0};
            pauseMs(50);
            continue;
        }
        Port p=sample();
        uint64_t now=clockMs()-start_ms;
        LinkPhase prev=test.phase;
        if (prev!=Finished) {
            note(&p,NoAction,0,NULL);
            if (!policy_rc && original==PicAuto) {
                linkStep(&test,&p,now,down&HidNpadButton_A,!focused || (down&HidNpadButton_B));
                if (test.phase==Stopping && test.ready_seen && prev==Watching && focused)
                    picture(&pad);
            }
        }
        if ((down&HidNpadButton_X) && (test.phase<=Armed || test.phase==Finished)) {
            char name[60];
            if (saveLog(name,sizeof(name))) snprintf(saved,sizeof(saved),"Saved %s",name);
            else strcpy(saved,"Save failed. Take a photo.");
        }
        if (prev==Armed && test.attempted) strcpy(saved,"Press X after cleanup to save.");
        if (focused && !quit && (now>=redraw || prev!=test.phase || down)) {
            draw(&p);
            redraw=now+250;
        }
        pauseMs(test.phase>Armed && test.phase<Finished ? 20 : 80);
    }
    if (!mgr) serviceClose(&omm);
    if (!session) i2csessionClose(&chip);
    if (!bus) i2cExit();
    if (!usb) serviceClose(&pm);
    consoleExit(NULL);
    if (!lock) appletUnlockExit();
    return 0;
}
