// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include "formats.h"
int main(void) {
    uint8_t bytes[]={
        9,2,47,0,1,1,0,0x80,0,
        9,4,3,1,1,1,2,32,0,
        16,36,1,1,0,1,1,0,0,0,8,0,0,0,0,0,
        6,36,2,1,4,24,
        7,5,1,5,0,2,1
    };
    FormatSet fs;
    assert(parseFormats(bytes,sizeof(bytes),3,&fs));
    assert(fs.n==1 && fs.v[0].alt==1 && fs.v[0].bits==24 && fs.v[0].channels==8);
    assert(fs.v[0].out==1 && fs.v[0].pcm && fs.v[0].packet==512);
    for(unsigned i=0;i<sizeof(bytes);i++) assert(!parseFormats(bytes,i,3,&fs));
    for(unsigned i=0;i<sizeof(bytes);i++) {
        uint8_t saved=bytes[i];
        for(unsigned j=0;j<256;j++) { bytes[i]=j; parseFormats(bytes,sizeof(bytes),3,&fs); }
        bytes[i]=saved;
    }
    assert(parseFormats(bytes,sizeof(bytes),4,&fs) && !fs.n);
    bytes[42]=0x81;assert(parseFormats(bytes,sizeof(bytes),3,&fs) && !fs.v[0].out);
    bytes[42]=1;bytes[43]=0x11;
    assert(parseFormats(bytes,sizeof(bytes),3,&fs) && !fs.v[0].out);
    bytes[15]=1;assert(parseFormats(bytes,sizeof(bytes),3,&fs) && !fs.n);
    Candidate c={.vid=0x05ac,.pid=0x1114,.cls=1,.sub=2,.protocol=32,.cfg=1,.num=3,.device=17};
    assert(acceptStream(c,17));
    c.handle=-1;
    Candidate a=c;
    a.handle=33;
    assert(availableStream(c,a));
    assert(!availableStream(c,c));
    a.num=4; assert(!availableStream(c,a)); a.num=3;
    a.device++; assert(!availableStream(c,a)); a.device--;
    a.alt=1; assert(!availableStream(c,a));
    assert(!acceptStream(c,18));
    c.alt=1;assert(!acceptStream(c,17));c.alt=0;
    c.num=0;assert(!acceptStream(c,17));c.num=4;assert(acceptStream(c,17));
    c.cfg=2;assert(!acceptStream(c,17));c.cfg=1;
    c.cls=3;assert(!acceptStream(c,17));c.cls=1;
    c.sub=1;assert(!acceptStream(c,17));c.sub=2;
    c.pid++;assert(!acceptStream(c,17));
    puts("Passed exact stream eligibility, USB audio format decoding, 12032 malformed variants, feedback and IN exclusion.");
}
