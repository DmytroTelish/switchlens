// SPDX-License-Identifier: GPL-2.0-or-later
#include <switch.h>
#include "shared.h"

static bool setOption(const char *path,int n) {
    FILE *fp=fopen(path,"wb");
    if (!fp) return false;
    bool ok=fputc('0'+n,fp)!=EOF;
    return !fclose(fp) && ok && option(path)==n;
}

static bool fetch(Status *out) {
    FILE *fp=fopen(STATUS_PATH,"rb");
    if (!fp) return false;
    Status tmp;
    bool ok=fread(&tmp,1,sizeof(tmp),fp)==sizeof(tmp) && tmp.magic==STUDIO_MAGIC;
    fclose(fp);
    if (ok) { tmp.message[sizeof(tmp.message)-1]=0; *out=tmp; }
    return ok;
}

int main(void) {
    padConfigureInput(8,HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeAny(&pad);
    consoleInit(NULL);
    const char *hint="Start unplugged. Connect the display when the service is ready.";
    Status s={0};
    uint64_t next=0;
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down=padGetButtonsDown(&pad);
        if (down&(HidNpadButton_Plus|HidNpadButton_Minus)) break;
        uint64_t now=armTicksToNs(armGetSystemTick())/1000000;
        if (now>=next || down) {
            int en=option(ENABLE_PATH)==1, pref=option(AUDIO_PATH);
            if (pref<0) pref=PreferUSB;
            if (down&HidNpadButton_A) {
                if (setOption(ENABLE_PATH,!en)) {
                    en=!en;
                    hint=en?"Enabled. Disconnect and reconnect the display.":"Disabled. The service will restore handheld.";
                } else hint="Could not save the automatic switching setting.";
            } else if (down&HidNpadButton_X) {
                if (setOption(AUDIO_PATH,(pref+1)%3)) {
                    pref=(pref+1)%3;
                    hint="Audio setting saved for the next display connection.";
                } else hint="Could not save audio selection.";
            }
            fetch(&s);
            bool live=s.magic==STUDIO_MAGIC && s.tick<=now && now-s.tick<15000;
            printf("\x1b[2J\x1b[1;1H\x1b[36m  STUDIO SWITCH                                      GAME DISPLAY   0.2\x1b[0m\n\n");
            printf("  Automatic switching     %s\n",en?"ON":"OFF");
            printf("  Audio preference        %s\n\n",preferenceName(pref));
            if (live) {
                printf("  Service                 %s\n",s.init_rc?"Inactive":stageName(s.stage));
                printf("  Display                 %s\n",s.usb_rc?"USB query unavailable":s.match?"Studio Display detected":"Waiting for USB match");
                printf("  Output                  %u x %u      DP %04X\n",s.width,s.height,s.dp);
                printf("  Audio route             %s%s\n",s.audio_rc?"Unavailable":routeName(s.route),
                       !s.audio_rc && !s.audio_info_rc && s.mute?" (muted)":"");
                printf("  USB audio interface     %s\n",s.usb_rc?"Unknown":s.stream?"Detected":"Not seen");
                printf("  Power                   %s\n",s.power_rc?"Unknown":s.role==2?"Switch supplies power":s.role==1?"External power":"Battery");
                if (s.battery_rc) printf("  Battery                 Unavailable\n");
                else printf("  Battery                 %u.%u%%   %s%s\n",s.battery/1000,s.battery/100%10,
                            s.charging?"Charging":"Not charging",s.gain?"   Net gain":"");
                printf("  Current / last TV time  %02u:%02u:%02u\n",(unsigned)(s.elapsed/3600000),
                       (unsigned)(s.elapsed/60000%60),(unsigned)(s.elapsed/1000%60));
                printf("\n  %s\n",s.message);
                printf("  Start %08X    USB %08X    Policy %08X\n",s.init_rc,s.usb_rc,s.policy_rc);
            } else printf("  Waiting for the boot service. Allow 30 seconds after boot.\n");
            printf("\n\x1b[33m  %s\x1b[0m\n\n",hint);
            printf("  A  %s automatic switching      X  Audio      +  Exit\n",en?"Disable":"Enable");
            consoleUpdate(NULL);
            next=now+1000;
        }
        svcSleepThread(30000000);
    }
    consoleExit(NULL);
    return 0;
}
