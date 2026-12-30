// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define SOUND_SETTINGS "sdmc:/switch/StudioSound/control.ini"
#define SOUND_SCALE "scale=20\n"
typedef struct { unsigned volume; bool muted; } SoundSettings;
enum {
    DefaultVolume=2, GameScale=10,
    LegacySize=sizeof("volume=025\nmute=0\n")-1,
    BoostSize=sizeof("boost=3\n")-1+LegacySize,
    SettingsSize=sizeof(SOUND_SCALE)-1+LegacySize
};

// A truncated or malformed update must never become a volume increase.
typedef enum { MixOk, MixMissing, MixIncomplete, MixInvalid } MixRead;
static inline MixRead readMix(const char *path,SoundSettings *out) {
    out->volume=DefaultVolume;
    out->muted=true;
    errno=0;
    FILE *fp=fopen(path,"rb");
    if (!fp) return errno==ENOENT ? MixMissing : MixIncomplete;
    char raw[SettingsSize+1],*b=raw;
    size_t n=fread(raw,1,sizeof raw,fp);
    bool error=ferror(fp);
    int code=errno;
    if (fclose(fp) || error) {
        if (error) errno=code;
        return MixIncomplete;
    }
    errno=0;
    if (n<LegacySize) return MixIncomplete;
    unsigned legacyGain=1;
    if (!memcmp(b,"scale=",6)) {
        if (n<SettingsSize) return MixIncomplete;
        if (n!=SettingsSize || memcmp(b,SOUND_SCALE,sizeof(SOUND_SCALE)-1)) return MixInvalid;
        b+=sizeof(SOUND_SCALE)-1;
    } else if (!memcmp(b,"boost=",6)) {
        if (n<BoostSize) return MixIncomplete;
        if (n!=BoostSize || b[6]<'0' || b[6]>'3' || b[7]!='\n') return MixInvalid;
        legacyGain=1u<<(b[6]-'0');
        b+=BoostSize-LegacySize;
    } else if (n!=LegacySize) return MixInvalid;
    if (memcmp(b,"volume=",7) ||
        memcmp(b+10,"\nmute=",6) || (b[16]!='0' && b[16]!='1') || b[17]!='\n') return MixInvalid;
    unsigned v=0;
    for (unsigned i=7;i<10;i++) {
        if (b[i]<'0' || b[i]>'9') return MixInvalid;
        v=v*10+(unsigned)(b[i]-'0');
    }
    if (v>100) return MixInvalid;
    // Convert legacy 5% levels once, rounding down. No second gain control.
    if (n!=SettingsSize) {
        if (v%5) return MixInvalid;
        v=v*legacyGain/GameScale;
    }
    out->volume=v;
    out->muted=b[16]=='1';
    return MixOk;
}

static inline bool readSettings(const char *path,SoundSettings *out) {
    MixRead result=readMix(path,out);
    if (result==MixMissing) out->muted=false;
    return result==MixOk || result==MixMissing;
}

static inline bool writeSettings(const char *path,SoundSettings s) {
    if (s.volume>100) return false;
    FILE *fp=fopen(path,"wb");
    if (!fp) return false;
    int n=fprintf(fp,SOUND_SCALE "volume=%03u\nmute=%d\n",s.volume,(int)s.muted);
    SoundSettings check;
    return !fclose(fp) && n==SettingsSize && readMix(path,&check)==MixOk &&
           check.volume==s.volume && check.muted==s.muted;
}
