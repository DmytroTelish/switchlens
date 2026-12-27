// SPDX-License-Identifier: GPL-2.0-or-later
// Temporary foreground diagnostic. No boot service, dock policy or PD commands.
#include <switch.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "observe.h"

static Service pm;
static I2cSession chip;
static Result pm_rc, psm_rc, i2c_rc, chip_rc;
static Trace trace;

// Atomic address select + repeated-start read, as in Atmosphere's ReadSingleRegister.
// There is no arbitrary command or register entry point. Avoid read-to-clear alerts.
static Result read_status(uint8_t selector, uint8_t *out, size_t len) {
    if (chip_rc) return chip_rc;
    if (!((len==2 && (selector==0x03 || selector==0x18)) ||
          (len==29 && selector==0x08))) return Skipped;
    const uint8_t list[] = {0x40, 1, selector, 0xc1, (uint8_t)len};
    return i2csessionExecuteCommandList(&chip,out,len,list,sizeof(list));
}

static Result read_word(uint8_t selector, uint32_t *out) {
    uint8_t value[2] = {0};
    Result rc = read_status(selector,value,sizeof(value));
    if (!rc) *out = value[0] | (uint32_t)value[1]<<8;
    return rc;
}

static Snapshot sample(void) {
    Snapshot s = {0};
    s.mode = appletGetOperationMode();
    s.resolution_rc = appletGetDefaultDisplayResolution(&s.width,&s.height);
    u8 cradle = 0;
    s.cradle_rc = appletGetCradleStatus(&cradle);
    if (!s.cradle_rc) s.cradle = cradle;

    // nn::usb::pm::IPmMainService GetPowerState and GetDataRole.
    s.power_rc = s.data_rc = pm_rc;
    if (!pm_rc) {
        s.power_rc = serviceDispatch(&pm, 1,
            .buffer_attrs = { SfBufferAttr_Out | SfBufferAttr_HipcMapAlias },
            .buffers = { { &s.pm, sizeof(s.pm) } });
        s.data_rc = serviceDispatchOut(&pm, 3, s.data);
        if (s.power_rc) s.pm = (PowerState){0};
        if (s.data_rc) s.data = 0;
    }
    s.psm_rc = s.enough_rc = psm_rc;
    if (!psm_rc) {
        PsmBatteryChargeInfoFields fields = {0};
        s.psm_rc = psmGetBatteryChargeInfoFields(&fields);
        if (!s.psm_rc) {
            s.psm_role = fields.usb_power_role;
            s.psm_type = fields.usb_charger_type;
            s.limit_mv = fields.charger_input_voltage_limit;
            s.limit_ma = fields.charger_input_current_limit;
        }
        bool enough = false;
        s.enough_rc = psmIsEnoughPowerSupplied(&enough);
        if (!s.enough_rc) s.enough = enough;
    }
    s.status_rc = read_word(0x03,&s.status);
    s.dp_rc = read_word(0x18,&s.dp);
    s.caps_rc = Skipped;
    // Only inspect the chip's cached source list on an attached, powered
    // sink with no fault or pending command. Never ask the partner for a list.
    bool pd_sink = (!s.power_rc && s.pm.power==1 && s.pm.charger==1) ||
                   (!s.psm_rc && s.psm_role==1 && s.psm_type==1);
    if (pd_sink && !s.status_rc && (s.status & 0x3483)==0x0480) {
        uint8_t raw[29] = {0};
        s.caps_rc = read_status(0x08,raw,sizeof(raw));
        if (!s.caps_rc && valid_caps(raw)) {
            s.cap_bytes = raw[0];
            for (unsigned i=0; i<raw[0]/4; ++i) s.caps[i]=le32(raw+1+4*i);
        }
    }
    return s;
}

#define DIRECTORY "sdmc:/switch/StudioProbe"
static bool save_trace(char *name, size_t length) {
    if (mkdir(DIRECTORY,0755) && errno != EEXIST) return false;
    for (unsigned i=1; i<=999; ++i) {
        snprintf(name,length,DIRECTORY "/trace-%03u.csv",i);
        int fd = open(name,O_WRONLY|O_CREAT|O_EXCL,0644);
        if (fd<0) {
            if (errno==EEXIST) continue;
            return false;
        }
        FILE *out = fdopen(fd,"w");
        if (!out) { close(fd); return false; }
        bool ok = write_trace(out,&trace,hosversionGet());
        if (fclose(out)) ok=false;
        return ok;
    }
    return false;
}

static const char *yesno(bool b) { return b ? "yes" : "no"; }
static void draw(const Snapshot *s, unsigned seconds, const char *message) {
    u32 os = hosversionGet();
    printf("\x1b[2J\x1b[1;1H\x1b[36m  STUDIO PROBE   /   USB-C monitor test         %us     HOS %u.%u.%u\x1b[0m\n",
           seconds,HOSVER_MAJOR(os),HOSVER_MINOR(os),HOSVER_MICRO(os));
    printf("  Observing only. No picture is expected on the monitor yet.\n\n");
    printf("\x1b[32m  1   Start unplugged for 3 seconds.\n");
    printf("  2   Connect to the Mac for 5 seconds. Unplug for 3 seconds.\n");
    printf("  3   Connect directly to the display input for 10 seconds.\n");
    printf("  4   Unplug, wait 3 seconds, then press X to save.\x1b[0m\n\n");
    printf("  SWITCH                         USB-C CONTROLLER\n");
    printf("  Data     %-21s %s\n",s->data_rc ? "--" : os_data(s->data),
           s->status_rc ? "--" : chip_data(s->status));
    const char *power = !s->power_rc ? power_role(s->pm.power) :
                        !s->psm_rc ? power_role(s->psm_role) : "--";
    printf("  Power    %-21s %s\n",power,s->status_rc || !(s->status&128) ?
           "--" : power_role(s->status&0x1000 ? 2 : 1));
    printf("  TV mode  %-21s ",s->mode==AppletOperationMode_Console ? "docked" : "handheld");
    if (!s->status_rc) printf("Status %04X   Busy %s   Fault %u",s->status,yesno(s->status&0x2000),s->status&3);
    printf("\n  Canvas   ");
    if (s->resolution_rc) printf("%-21s ","--");
    else printf("%4d x %-14d ",s->width,s->height);
    if (!s->dp_rc) printf("DP %04X   Enabled %s   Signal %s",s->dp,yesno(s->dp&0x8000),yesno(s->dp&128));
    printf("\n\n  Power limits  ");
    if (s->psm_rc) printf("--");
    else printf("%u mV / %u mA",s->limit_mv,s->limit_ma);
    printf("     Enough power reported  %s\n",s->enough_rc ? "--" : yesno(s->enough));
    printf("  Cached source offers  ");
    if (s->cap_bytes) printf("%u     Data role swap flag  %s",s->cap_bytes/4,yesno(s->caps[0]&(1u<<25)));
    else printf("--");
    printf("\n\n  READ RESULTS    00000000 = OK    7FFFFFFF = skipped    -- = unavailable\n");
    printf("  USB power %08X    USB data %08X    Battery %08X\n",s->power_rc,s->data_rc,s->psm_rc);
    printf("  Status    %08X    DP state %08X    Offers  %08X\n",s->status_rc,s->dp_rc,s->caps_rc);
    printf("\n  %u rows in memory. Only X writes a file.\n", trace.count>History ? History : trace.count);
    printf("\x1b[33m  %s\x1b[0m\n\n",message);
    printf("  X   Save CSV            Y   Clear memory            + or -   Exit\n");
    consoleUpdate(NULL);
}

int main(void) {
    padConfigureInput(8,HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeAny(&pad);
    consoleInit(NULL);
    printf("  Studio Probe   /   Opening read-only status services\n");
    consoleUpdate(NULL);
    psm_rc = psmInitialize();
    pm_rc = smGetService(&pm,"usb:pm");
    i2c_rc = i2cInitialize();
    chip_rc = i2c_rc ? i2c_rc : i2cOpenSession(&chip,I2cDevice_Bm92t30mwv);
    char message[76] = "No file saved yet.";
    u64 start = armGetSystemTick();
    u64 next = 0;
    while (appletMainLoop()) {
        if (appletGetFocusState()!=AppletFocusState_InFocus) {
            svcSleepThread(50000000);
            continue;
        }
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & (HidNpadButton_Plus|HidNpadButton_Minus)) break;
        if (down & HidNpadButton_Y) {
            trace.count = 0;
            start = armGetSystemTick();
            next = 0;
            strcpy(message,"New capture. Saved files are unchanged.");
        }
        u64 ms = armTicksToNs(armGetSystemTick()-start)/1000000;
        if (ms>=next || (down & HidNpadButton_X)) {
            Snapshot s = sample();
            record(&trace,(uint32_t)ms,&s);
            if (down & HidNpadButton_X) {
                char name[56];
                if (save_trace(name,sizeof(name))) snprintf(message,sizeof(message),"Saved %s",name);
                else strcpy(message,"Save failed. Take a photo with the display connected.");
            }
            draw(&s,(unsigned)(ms/1000),message);
            next=ms+250;
        }
        svcSleepThread(16000000);
    }
    if (!chip_rc) i2csessionClose(&chip);
    if (!i2c_rc) i2cExit();
    if (!pm_rc) serviceClose(&pm);
    if (!psm_rc) psmExit();
    consoleExit(NULL);
    return 0;
}
