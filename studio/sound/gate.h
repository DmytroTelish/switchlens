// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <errno.h>
#include <sys/stat.h>
#include "../shared.h"
static inline bool stopOnPower(uint32_t rc,unsigned state) {
    // Ignore a lone initial Awake notification. Cancellation is latched.
    return rc || state!=0;
}
// NULL means the grant is live. Keep launcher and worker checks identical.
static inline const char *soundIssue(const Status *s,uint64_t now,int enabled) {
    if (enabled!=1) return enabled<0 ? "enable_read" : "disabled";
    if (s->magic!=STUDIO_MAGIC) return "status_version";
    if (s->tick>now) return "status_future";
    if (now-s->tick>=7000) return "status_stale";
    if (s->init_rc || s->usb_rc || s->power_rc || s->policy_rc) return "service_error";
    if (s->stage!=Playing || s->mode!=1 || s->policy!=2) return "tv_state";
    if (s->match!=1) return "display_match";
    if (s->stream!=1 || s->protocol!=32) return "audio_interface";
    if (s->data!=1 || (s->role!=1 && s->role!=2)) return "usb_role";
    if (s->dp!=0x808a && s->dp!=0x818a) return "dp_state";
    return NULL;
}
static inline bool soundLive(const Status *s,uint64_t now,int enabled) {
    return !soundIssue(s,now,enabled);
}

static inline const char *soundStatusIssue(const char *stop,const char *status,
                                            const char *enable,uint64_t (*clockMs)(void)) {
    struct stat st;
    if (!stat(stop,&st)) return "stop_flag";
    if (errno!=ENOENT) return "stop_stat";
    errno=0;
    FILE *fp=fopen(status,"rb");
    if (!fp) return "status_open";
    Status s;
    bool full=fread(&s,1,sizeof s,fp)==sizeof s;
    bool extra=full && fgetc(fp)!=EOF;
    bool error=ferror(fp);
    int code=errno;
    if (fclose(fp) || error) {
        if (error) errno=code;
        return "status_read";
    }
    errno=0;
    if (!full) return "status_short";
    if (extra) return "status_extra";
    int enabled=option(enable);
    return soundIssue(&s,clockMs(),enabled);
}
