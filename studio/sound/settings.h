// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define SOUND_SETTINGS "sdmc:/switch/StudioSound/control.ini"
typedef struct { unsigned volume; bool muted; unsigned boost; } SoundSettings;
enum { DefaultVolume=25, BoostSize=8, LegacySize=sizeof("volume=025\nmute=0\n")-1, SettingsSize=BoostSize+LegacySize };

// A truncated or malformed update must never become a volume increase.
typedef enum { MixOk, MixMissing, MixIncomplete, MixInvalid } MixRead;
static inline MixRead readMix(const char *path,SoundSettings *out) {
    out->boost=0;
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
    if (n<LegacySize || (n<SettingsSize && !memcmp(b,"boost=",6))) return MixIncomplete;
    // 0.2.0 has no prefix. A partial boosted record cannot become a
    // legacy record, even if truncated to exactly the old byte length.
    unsigned boost=0;
    if (n==SettingsSize) {
        if (memcmp(b,"boost=",6) || b[6]<'0' || b[6]>'3' || b[7]!='\n') return MixInvalid;
        boost=b[6]-'0';
        b+=BoostSize;
    } else if (n!=LegacySize) return MixInvalid;
    if (memcmp(b,"volume=",7) ||
        memcmp(b+10,"\nmute=",6) || (b[16]!='0' && b[16]!='1') || b[17]!='\n') return MixInvalid;
    unsigned v=0;
    for (unsigned i=7;i<10;i++) {
        if (b[i]<'0' || b[i]>'9') return MixInvalid;
        v=v*10+(unsigned)(b[i]-'0');
    }
    if (v>100 || v%5) return MixInvalid;
    out->boost=boost;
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
    if (s.boost>3 || s.volume>100 || s.volume%5) return false;
    FILE *fp=fopen(path,"wb");
    if (!fp) return false;
    int n=fprintf(fp,"boost=%u\nvolume=%03u\nmute=%d\n",s.boost,s.volume,(int)s.muted);
    SoundSettings check;
    return !fclose(fp) && n==SettingsSize && readSettings(path,&check) &&
           check.boost==s.boost && check.volume==s.volume && check.muted==s.muted;
}
