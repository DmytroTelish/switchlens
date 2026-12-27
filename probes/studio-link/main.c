// SPDX-License-Identifier: GPL-2.0-or-later
// Studio Link: one temporary DP handshake. No dock-mode or power requests.
#include <switch.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "link_test.h"

static LinkTest test;
static I2cSession chip;
static Service pm;
static Result service_rc;
static uint64_t start_ms;
static uint64_t clockMs(void) { return armTicksToNs(armGetSystemTick())/1000000; }

static const char *phases[] = {"unplug", "stabilize", "ready", "enter", "configure",
                              "signal", "stop", "exit", "done"};
static const char *actions[] = {"sample","baseline","enter","caps","confirm",
                               "pins","configure","exit"};
typedef struct {
    uint64_t ms;
    Port port;
    LinkAction action;
    LinkPhase phase;
    uint32_t rc;
    uint8_t pin, len;
    uint32_t vdo;
} Entry;
enum { Rows = 512 };
static Entry history[Rows];
static unsigned count;

static void note(const Port *p, LinkAction action, Result rc, const uint8_t *caps) {
    Entry *e = &history[count++ % Rows];
    *e = (Entry){clockMs()-start_ms,*p,action,test.phase,rc,test.pin,0,0};
    if (caps && !rc) {
        e->len = caps[0];
        if (e->len == 4) e->vdo = le32(caps+1);
    }
}

#define DIRECTORY "sdmc:/switch/StudioLink"
static bool save(char *path, size_t size) {
    if (mkdir(DIRECTORY,0755) && errno != EEXIST) return false;
    for (unsigned i=1; i<=999; ++i) {
        snprintf(path,size,DIRECTORY "/link-%03u.csv",i);
        int fd = open(path,O_WRONLY|O_CREAT|O_EXCL,0644);
        if (fd < 0) { if (errno == EEXIST) continue; return false; }
        FILE *f=fdopen(fd,"w");
        if (!f) { close(fd); return false; }
        fputs("ms,phase,action,port_rc,action_rc,status1,dp,data,power,mv,pdo,rdo,"
              "mode,cradle,length,vdo,pin,stable_ready,outcome,cleanup\n",f);
        for (unsigned j=count>Rows?count-Rows:0; j<count; ++j) {
            Entry *e=&history[j%Rows];
            Port *p=&e->port;
            fprintf(f,"%llu,%s,%s,%08x,%08x,%04x,%04x,%u,%u,%u,%08x,%08x,"
                      "%u,%u,%u,%08x,%02x,%d,\"%s\",\"%s\"\n",
                    (unsigned long long)e->ms,phases[e->phase],actions[e->action],
                    p->rc,e->rc,p->status,p->dp,p->data,p->power.power,p->power.voltage,
                    p->power.pdo,p->power.rdo,p->mode,p->cradle,e->len,e->vdo,e->pin,
                    test.ready_seen,test.result?test.result:"No attempt",
                    test.cleanup?test.cleanup:"No command sent");
        }
        bool ok=!ferror(f);
        if (fclose(f)) ok=false;
        return ok;
    }
    return false;
}

static Result readReg(uint8_t reg, uint8_t *out, uint8_t n) {
    // Do not read the shared alert register. The OS owns its interrupts.
    if (!((n==2 && (reg==3 || reg==0x18)) || (n==5 && reg==0x50))) return Skipped;
    const uint8_t list[]={0x40,1,reg,0xc1,n};
    return i2csessionExecuteCommandList(&chip,out,n,list,sizeof(list));
}

static Port sample(void) {
    Port p={.rc=service_rc};
    if (p.rc) return p;
    p.mode=appletGetOperationMode();
    u8 cradle=0, b[2]={0};
    p.rc=appletGetCradleStatus(&cradle);
    if (p.rc) return p;
    p.cradle=cradle;
    p.rc=serviceDispatch(&pm,1,
        .buffer_attrs={ SfBufferAttr_Out | SfBufferAttr_HipcMapAlias },
        .buffers={ { &p.power, sizeof(p.power) } });
    if (p.rc) return p;
    p.rc=serviceDispatchOut(&pm,3,p.data);
    if (p.rc) return p;
    p.rc=readReg(0x18,b,2);
    if (p.rc) return p;
    p.dp=b[0] | b[1]<<8;
    p.rc=readReg(0x03,b,2);
    if (!p.rc) p.status=b[0] | b[1]<<8;
    return p;
}

uint32_t linkPerform(LinkAction action, uint8_t bytes[5], uint8_t pin) {
    // Recheck the host and plug side at every operation. Only the three
    // automatic DP commands and a validated C/D configuration can be sent.
    static const u8 enter[]={0x05,0x31,0x31};
    static const u8 configure[]={0x05,0x36,0x36};
    static const u8 leave[]={0x05,0x3b,0x3b};
    const u8 cfg[]={0x60,4,6,pin,0,0};
    Port p=sample();
    Result rc=Skipped;
    if (!linkCanAct(&test,&p,action,pin) || clockMs()-start_ms-test.last_tick > 500) {
        test.interrupted=true;
        goto finish;
    }
    switch (action) {
        case ReadBefore: case ReadCaps: case ConfirmCaps:
            rc=readReg(0x50,bytes,5);
            break;
        case Enter:
            rc=i2csessionSendAuto(&chip,enter,sizeof(enter),I2cTransactionOption_All);
            break;
        case SetPins:
            rc=i2csessionSendAuto(&chip,cfg,sizeof(cfg),I2cTransactionOption_All);
            break;
        case Configure:
            rc=i2csessionSendAuto(&chip,configure,sizeof(configure),I2cTransactionOption_All);
            break;
        case ExitDP:
            rc=i2csessionSendAuto(&chip,leave,sizeof(leave),I2cTransactionOption_All);
            break;
        default: break;
    }
finish:
    note(&p,action,rc,action==ReadBefore ? NULL : bytes);
    return rc;
}

static void draw(const Port *p, const char *saved) {
    const char *instruction;
    switch (test.phase) {
        case NeedUnplug: instruction="Start with the Switch unplugged for one second."; break;
        case WaitHost: instruction=linkGuard(p);
            if (!instruction) instruction="Hold steady while the connection settles.";
            break;
        case Armed: instruction="Studio Display cable only. Press A for one link test."; break;
        case Finished: instruction="Unplug the cable. Press X to save, then + to exit."; break;
        default: instruction="Keep cable connected. B cancels and starts cleanup."; break;
    }
    printf("\x1b[2J\x1b[1;1H\x1b[36m  STUDIO LINK    /    DisplayPort handshake        0.1.0\x1b[0m\n\n");
    printf("  A black monitor is expected. This test does not force TV mode.\n");
    printf("  Use the display's video input. Do not use a dock or hub.\n\n");
    printf("\x1b[33m  %s\x1b[0m\n\n",instruction);
    printf("  Stage      %-14s       Read result    %08X\n",phases[test.phase],p->rc);
    if (!p->rc) {
        printf("  Data       %-14s       Power          %s\n",os_data(p->data),power_role(p->power.power));
        printf("  Status     %04X                 DP status      %04X\n",p->status,p->dp);
    } else printf("  USB-C readings unavailable\n\n");
    if (test.pin) {
        printf("  Connector  %-14s       Selected pin   %c\n",
               test.caps[1]&0x40?"receptacle":"plug",test.pin==4?'C':'D');
        printf("  Pin masks  plug %02X   receptacle %02X\n",test.caps[2],test.caps[3]);
    } else printf("  Pins       No verified selection\n\n");
    printf("\n  Result     %s\n",test.result?test.result:"Pending");
    printf("  Cleanup    %s\n\n",test.cleanup?test.cleanup:"--");
    printf("\x1b[32m  %s\x1b[0m\n\n",saved);
    printf("  X  Save log when idle           + or -  Exit\n");
    consoleUpdate(NULL);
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
    char saved[76]="No log saved.";
    bool quit=false;
    uint64_t redraw=0;
    start_ms=clockMs();
    for (;;) {
        if (!quit && !appletMainLoop()) quit=true;
        const bool focused=!quit && appletGetFocusState()==AppletFocusState_InFocus;
        padUpdate(&pad);
        u64 down=focused ? padGetButtonsDown(&pad) : 0;
        if (down & (HidNpadButton_Plus|HidNpadButton_Minus)) quit=true;
        bool active=test.phase>Armed && test.phase<Finished;
        if (quit && !active) break;
        if (!focused && !active) {
            if (!test.attempted && test.phase!=Finished) test=(LinkTest){0};
            svcSleepThread(50000000);
            continue;
        }
        Port p=sample();
        uint64_t now=clockMs()-start_ms;
        LinkPhase prev=test.phase;
        if (prev!=Finished) {
            note(&p,NoAction,0,NULL);
            linkStep(&test,&p,now,down&HidNpadButton_A,
                     quit || !focused || (down&HidNpadButton_B));
            if (test.phase==Finished) note(&p,NoAction,0,NULL);
        }
        if ((down&HidNpadButton_X) && (test.phase<=Armed || test.phase==Finished)) {
            char name[56];
            if (save(name,sizeof(name))) snprintf(saved,sizeof(saved),"Saved %s",name);
            else strcpy(saved,"Save failed. Take a photo.");
        }
        if (test.attempted && prev==Armed) strcpy(saved,"Press X after the test to save.");
        if (focused && !quit && (now>=redraw || prev!=test.phase || down)) {
            draw(&p,saved);
            redraw=now+250;
        }
        svcSleepThread(test.phase>Armed && test.phase<Finished ? 20000000 : 80000000);
    }
    if (!session) i2csessionClose(&chip);
    if (!bus) i2cExit();
    if (!usb) serviceClose(&pm);
    consoleExit(NULL);
    return 0;
}
