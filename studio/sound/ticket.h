// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef STUDIO_SOUND_ROOT
#define STUDIO_SOUND_ROOT "sdmc:/switch/StudioSound/"
#endif
#define SOUND_STOP STUDIO_SOUND_ROOT "stop.flag"
#define SOUND_TICKET STUDIO_SOUND_ROOT "activate.bin"
#define SOUND_PENDING STUDIO_SOUND_ROOT "activate.tmp"

// Local handoff between the launcher and one process. Milliseconds since boot.
typedef struct { uint64_t pid, issued, launcher, play; } SoundTicket;
static inline bool absent(const char *path) {
    struct stat st;
    return stat(path,&st)<0 && errno==ENOENT;
}
static inline bool ticketClear(void) {
    return absent(SOUND_STOP) && absent(SOUND_TICKET) && absent(SOUND_PENDING);
}

static inline bool issueTicket(uint64_t pid,uint64_t now,uint64_t launcher,bool play) {
    if (!pid || !now || !launcher || launcher==pid || !ticketClear()) return false;
    int fd=open(SOUND_PENDING,O_WRONLY|O_CREAT|O_EXCL,0600);
    if (fd<0) return false;
    SoundTicket ticket={pid,now,launcher,play};
    bool ok=write(fd,&ticket,sizeof ticket)==(ssize_t)sizeof ticket;
    // Publish a complete record only. A failed write leaves a harmless
    // staging file for the launcher to clear once the process has exited.
    return !close(fd) && ok && absent(SOUND_STOP) && absent(SOUND_TICKET) &&
           !rename(SOUND_PENDING,SOUND_TICKET);
}

static inline bool takeTicket(uint64_t pid,uint64_t now,uint64_t *launcher,bool *play) {
    if (!pid || !absent(SOUND_STOP)) return false;
    FILE *file=fopen(SOUND_TICKET,"rb");
    if (!file) return false;
    SoundTicket ticket;
    bool ok=fread(&ticket,1,sizeof ticket,file)==sizeof ticket &&
            fgetc(file)==EOF && !ferror(file);
    if (fclose(file) || !ok || ticket.pid!=pid || !ticket.issued ||
        !ticket.launcher || ticket.launcher==pid || ticket.play>1 || now<ticket.issued ||
        now-ticket.issued>=3000 || !absent(SOUND_STOP) || unlink(SOUND_TICKET)) return false;
    *launcher=ticket.launcher;
    *play=ticket.play!=0;
    return true;
}
