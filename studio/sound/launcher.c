// SPDX-License-Identifier: GPL-2.0-or-later
// Foreground, manual launch of one Studio Sound trial. No boot configuration.
#include <stdio.h>
#ifdef __SWITCH__
#include <switch.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "gate.h"
#include "ticket.h"

#define SOUND_TITLE UINT64_C(0x4200000000534441)
// Atmosphere pm::ResultProcessNotFound, module 15 description 1.
enum { WorkerAbsent=0x20f };

#ifdef __SWITCH__
static uint64_t nowMs(void) { return armTicksToNs(armGetSystemTick())/1000000; }
static uint64_t launcherPid(void) {
    u64 pid=0;
    return svcGetProcessId(&pid,CUR_PROCESS_HANDLE) ? 0 : pid;
}
static int currentEnabled(void) { return option(ENABLE_PATH); }
static bool readStatus(Status *out) {
    FILE *file=fopen(STATUS_PATH,"rb");
    if (!file) return false;
    bool ok=fread(out,1,sizeof *out,file)==sizeof *out &&
            fgetc(file)==EOF && !ferror(file);
    return !fclose(file) && ok;
}
static int stopState(void) {
    struct stat st;
    if (!stat(SOUND_STOP,&st)) return 1;
    return errno==ENOENT ? 0 : -1;
}
static bool createStop(void) {
    int fd=open(SOUND_STOP,O_WRONLY|O_CREAT|O_EXCL,0600);
    if (fd<0) return errno==EEXIST;
    return close(fd)==0;
}
#endif

typedef struct {
    uint64_t entered, first, last;
    bool ready, tracking, attempted, play, activated, stopOk, reset;
    const char *message;
    uint32_t rc;
} Trial;

static void observe(Trial *t) {
    Status s;
    t->ready=false;
    int enabled=currentEnabled();
    if (!readStatus(&s) || !soundLive(&s,nowMs(),enabled) || stopState()!=0 || !ticketClear() ||
        (t->tracking && s.tick<t->last)) {
        t->tracking=false;
        return;
    }
    // A status file from an earlier boot can look recent. Require a freshly
    // published successor, including one sample from this launcher session.
    if (!t->tracking) t->first=s.tick;
    t->tracking=true;
    t->last=s.tick;
    t->ready=s.tick>t->first && s.tick>=t->entered && !t->attempted;
}

static bool clearStale(const char *path) {
    return !unlink(path) || errno==ENOENT;
}

static void pollTrial(Trial *t,bool start,bool stop) {
    observe(t);
    if (!stop && (!start || !t->ready)) return;
    t->rc=pmshellInitialize();
    if (t->rc) {
        t->message="Process manager unavailable.";
        return;
    }
    u64 pid=0;
    t->rc=pmshellGetProcessId(&pid,SOUND_TITLE);
    if (t->rc && R_VALUE(t->rc)!=WorkerAbsent) {
        t->message="Could not check the Studio Sound worker.";
    } else if (stop) {
        t->reset=t->rc!=0;
        if (t->rc) {
            // Only a proven absent worker permits clearing a stale stop.
            bool ok=clearStale(SOUND_TICKET) && clearStale(SOUND_PENDING) &&
                    clearStale(SOUND_STOP) && ticketClear();
            t->stopOk=ok;
            t->message=ok ? "Worker absent. Trial flags reset." : "Could not clear trial flags.";
            t->rc=0;
        } else {
            int flag=stopState();
            bool ok=flag==1 || (flag==0 && createStop());
            t->stopOk=ok;
            t->message=ok ? "Stop requested. Let the worker finish." : "Could not request a stop.";
        }
        t->ready=false;
    } else if (!t->rc) {
        t->message="Trial already running. Press + to return to the game.";
    } else {
        // PM can take time. Recheck all local requirements after the IPC.
        observe(t);
        if (!t->ready) {
            t->message="Display status changed. No trial launched.";
            t->rc=0;
        } else {
            const NcmProgramLocation location={.program_id=SOUND_TITLE,.storageID=NcmStorageId_None};
            t->rc=pmshellLaunchProgram(0,&location,&pid);
            if (t->rc) t->message="Launch failed. Exit and report this code.";
            else {
                observe(t);
                t->activated=t->ready && issueTicket(pid,nowMs(),launcherPid(),t->play);
                t->message=t->activated ?
                    "Armed. Press +, go HOME and start or resume the game." :
                    "Trial not activated. Wait for exit, then press Y to reset.";
            }
            t->attempted=true;
            t->ready=false;
        }
    }
    pmshellExit();
}

#ifdef SOUND_OVERLAY
#include "panel.h"
PanelResult soundPanel(PanelAction action) {
    static Trial panel;
    if (!panel.entered) panel.entered=nowMs();
    uint32_t rc=pmshellInitialize();
    if (rc) return (PanelResult){PanelError,rc};
    u64 pid=0;
    rc=pmshellGetProcessId(&pid,SOUND_TITLE);
    pmshellExit();
    if (rc && R_VALUE(rc)!=WorkerAbsent) return (PanelResult){PanelError,rc};
    if (action==PanelStop) {
        panel.stopOk=false;
        pollTrial(&panel,false,true);
        if (!panel.stopOk) return (PanelResult){PanelError,panel.rc};
        PanelState state=panel.reset ? PanelReset : PanelStopping;
        panel=(Trial){.entered=nowMs()};
        return (PanelResult){state,0};
    }
    if (!rc) return (PanelResult){stopState()==1 ? PanelStopping : PanelRunning,0};
    if (panel.attempted) panel=(Trial){.entered=nowMs()};
    if (stopState()!=0 || !ticketClear()) return (PanelResult){PanelBlocked,0};
    panel.play=true;
    pollTrial(&panel,action==PanelStart,false);
    if (panel.rc) return (PanelResult){PanelError,panel.rc};
    if (panel.attempted) return (PanelResult){panel.activated ? PanelStarting : PanelBlocked,0};
    return (PanelResult){panel.ready ? PanelReady : PanelWaiting,0};
}
#elif defined(__SWITCH__)
int main(void) {
    padConfigureInput(8,HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeAny(&pad);
    consoleInit(NULL);
    Trial t={.entered=nowMs()};
    uint64_t next=0;
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down=padGetButtonsDown(&pad);
        if (down&(HidNpadButton_Plus|HidNpadButton_Minus)) break;
        uint64_t now=nowMs();
        if (now>=next || down) {
            t.play=(down&HidNpadButton_A)!=0;
            pollTrial(&t,down&(HidNpadButton_X|HidNpadButton_A),down&HidNpadButton_Y);
            printf("\x1b[2J\x1b[1;1H\x1b[36m  STUDIO SOUND     /     GAME AUDIO TEST\x1b[0m\n\n");
            puts("  Keep TV mode on. No game needs to be open yet.");
            puts("  A for game audio or X for the 30-second test. Then + and HOME.");
            puts("  Start a game within 90 seconds. Close the host app if prompted.");
            puts("  Allow 45 seconds for audio. Only the test plays reference pulses.");
            puts("  Open Studio Sound in Ultrahand to change volume, mute or stop.");
            puts("  Stop before sleep or disconnect.\n");
            if (!t.attempted)
                puts(t.ready ? "  READY    A  Game playback     X  Speaker test" :
                               "  Waiting for two live Studio Display updates and clear flags.");
            if (t.message) printf("\n  %s\n",t.message);
            if (t.rc) printf("  Result %08X\n",(unsigned)t.rc);
            puts("\n  Y  Stop trial or reset flags when idle      +  Exit launcher");
            consoleUpdate(NULL);
            next=now+500;
        }
        svcSleepThread(30000000);
    }
    consoleExit(NULL);
    return 0;
}
#endif
