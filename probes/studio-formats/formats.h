// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include "../studio-lab/sound.h"

enum { CacheSize=8192 };
static inline unsigned descriptorLength(const uint8_t *header,size_t count) {
    if (count<9 || header[0]!=9 || header[1]!=2 || header[5]!=1) return 0;
    unsigned n=header[2]+256u*header[3];
    return n>=9 && n<=CacheSize?n:0;
}
static inline bool sameHeader(const uint8_t header[9],const uint8_t *full,size_t n) {
    return n>=9 && descriptorLength(header,9)==n && !memcmp(header,full,9);
}

typedef struct {
    uint32_t vid,pid,cls,sub,protocol,cfg,num,alt,device;
    int32_t handle;
} Candidate;
static inline bool acceptStream(Candidate c,uint32_t device) {
    return c.device==device && c.vid==0x05ac && c.pid==0x1114 &&
        c.cls==1 && c.sub==2 && c.protocol==32 && c.cfg==1 && !c.alt &&
        (c.num==3 || c.num==4);
}

// QueryAll returns -1 for every handle. Only QueryAvailable supplies a usable one.
static inline bool availableStream(Candidate seen,Candidate freeStream) {
    return acceptStream(seen,seen.device) && acceptStream(freeStream,seen.device) &&
        seen.num==freeStream.num && freeStream.handle>=0;
}

typedef struct {
    unsigned alt,channels,slot,bits,out,packet,interval;
    bool pcm;
} Format;
typedef struct { Format v[32]; unsigned n; } FormatSet;

// Configuration 1 on this display embeds HID report data after the
// complete audio function. Only recognize the measured function boundary.
// Other layouts still have to parse through the entire response.
static inline size_t audioLimit(const uint8_t *b,size_t size) {
    if (size!=1872 || descriptorLength(b,size)!=size || b[4]!=10) return size;
    static const struct { unsigned pos,num,alt,sub; } interfaces[]={
        {754,2,0,1},{881,3,0,2},{890,3,1,2},{936,4,0,2},{945,4,1,2}
    };
    size_t cursor=9;
    for (unsigned j=0;j<sizeof(interfaces)/sizeof(*interfaces);j++) {
        while (cursor<interfaces[j].pos) {
            unsigned n=b[cursor];
            if (n<2 || n>interfaces[j].pos-cursor) return size;
            cursor+=n;
        }
        const uint8_t *p=b+interfaces[j].pos;
        if (p[0]!=9 || p[1]!=4 || p[2]!=interfaces[j].num || p[3]!=interfaces[j].alt ||
            p[5]!=1 || p[6]!=interfaces[j].sub || p[7]!=32) return size;
    }
    const uint8_t *next=b+991;
    if (next[0]!=9 || next[1]!=4 || next[2]!=5 || next[3] || next[5]!=3 || next[6]) return size;
    return 991;
}

static inline bool parseFormats(const uint8_t *b,size_t size,unsigned num,FormatSet *fs) {
    *fs=(FormatSet){0};
    if (size<9 || b[0]!=9 || b[1]!=2 || b[5]!=1 ||
        (size_t)(b[2]+256*b[3])!=size) return false;
    Format *cur=NULL;
    const size_t limit=audioLimit(b,size);
    for (size_t i=9;i<limit;) {
        const uint8_t *p=b+i;
        unsigned n=p[0];
        if (n<2 || n>limit-i) return false;
        if (p[1]==4) {
            if (n<9) return false;
            cur=NULL;
            if (p[2]==num && p[3] && p[5]==1 && p[6]==2 && p[7]==32) {
                if (fs->n>=32) return false;
                cur=&fs->v[fs->n++];
                cur->alt=p[3];
            }
        } else if (cur && p[1]==36 && n>=3) {
            if (p[2]==1 && n>=16) {
                cur->channels=p[10];
                cur->pcm=p[5]==1 && (p[6]&1);
            } else if (p[2]==2 && n>=6 && p[3]==1) {
                cur->slot=p[4];cur->bits=p[5];
            }
        } else if (cur && p[1]==5 && n>=7 && outData(p[2],p[3],p[4]+256*p[5])) {
            cur->out=p[2];cur->packet=p[4]+256*p[5];cur->interval=p[6];
        }
        i+=n;
    }
    return true;
}
