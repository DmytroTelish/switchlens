// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "engine.h"
#define STUDIO_DIR "sdmc:/switch/StudioSwitch"
#define ENABLE_PATH STUDIO_DIR "/enabled.flag"
#define AUDIO_PATH STUDIO_DIR "/audio.flag"
#define STATUS_PATH STUDIO_DIR "/status.bin"
#define CSV_PATH STUDIO_DIR "/events.csv"
#define PREVIOUS_PATH STUDIO_DIR "/earlier.csv"
#define STUDIO_MAGIC 0x53570101u

typedef struct {
    uint32_t magic, stage;
    uint64_t tick, elapsed;
    uint32_t init_rc, usb_rc, policy_rc, power_rc, audio_rc, battery_rc;
    uint32_t status, dp, role, data, interfaces, protocol, policy, mode;
    uint32_t battery, charging, gain, route, tv_rc, restore_rc, audio_set_rc;
    uint32_t match, stream, volume, mute, width, height, audio_info_rc;
    char message[64];
} Status;

static inline const char *stageName(unsigned n) {
    static const char *names[]={"Waiting","Connecting","Switching","TV mode",
        "Restoring","Disconnecting","Replug required"};
    return n<=WaitReplug ? names[n] : "Unknown";
}
static inline const char *routeName(unsigned n) {
    static const char *names[]={"Unknown","Switch speakers","Headphones","TV","USB","Bluetooth"};
    return n<6 ? names[n] : "Unknown";
}
static inline const char *preferenceName(unsigned n) {
    return n==PreferUSB?"Display USB":n==PreferInternal?"Switch speakers":"System default";
}
static inline int option(const char *path) {
    FILE *fp=fopen(path,"rb");
    if (!fp) return -1;
    int v=fgetc(fp);
    bool valid=fgetc(fp)==EOF && !ferror(fp) && v>='0' && v<='2';
    fclose(fp);
    return valid ? v-'0' : -1;
}
