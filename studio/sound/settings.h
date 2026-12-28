// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define SOUND_SETTINGS "sdmc:/switch/StudioSound/control.ini"
typedef struct { unsigned volume; bool muted; } SoundSettings;
enum { DefaultVolume=25, SettingsSize=sizeof("volume=025\nmute=0\n")-1 };

// A truncated or malformed update must never become a volume increase.
static inline bool readSettings(const char *path,SoundSettings *out) {
    out->volume=DefaultVolume;
    out->muted=true;
    FILE *fp=fopen(path,"rb");
    if (!fp) {
        if (errno!=ENOENT) return false;
        out->muted=false;
        return true;
    }
    char b[SettingsSize+1];
    size_t n=fread(b,1,sizeof b,fp);
    bool error=ferror(fp);
    if (fclose(fp) || error || n!=SettingsSize || memcmp(b,"volume=",7) ||
        memcmp(b+10,"\nmute=",6) || (b[16]!='0' && b[16]!='1') || b[17]!='\n') return false;
    unsigned v=0;
    for (unsigned i=7;i<10;i++) {
        if (b[i]<'0' || b[i]>'9') return false;
        v=v*10+(unsigned)(b[i]-'0');
    }
    if (v>100 || v%5) return false;
    out->volume=v;
    out->muted=b[16]=='1';
    return true;
}

static inline bool writeSettings(const char *path,SoundSettings s) {
    if (s.volume>100 || s.volume%5) return false;
    FILE *fp=fopen(path,"wb");
    if (!fp) return false;
    int n=fprintf(fp,"volume=%03u\nmute=%d\n",s.volume,(int)s.muted);
    SoundSettings check;
    return !fclose(fp) && n==SettingsSize && readSettings(path,&check) &&
           check.volume==s.volume && check.muted==s.muted;
}
