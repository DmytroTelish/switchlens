// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include <string.h>
#include "speaker.h"

static Step fault,logSteps[32];
static unsigned n;
static bool action(Step s) {
    assert(n<32);
    logSteps[n++]=s;
    return s!=fault;
}
static int indexOf(Step s) {
    for (unsigned i=0;i<n;i++) if(logSteps[i]==s) return i;
    return -1;
}
static void recovery(void) {
    assert(!speakerTrial(false,action) && !n);
    for (fault=NoFailure;fault<=IdleCheck;fault++) {
        n=0;
        bool ok=speakerTrial(true,action);
        assert(ok==(fault==NoFailure));
        assert(indexOf(Claim)==0);
        if (fault==Claim) {assert(n==1); continue;}
        assert(logSteps[n-1]==Release);
        if (fault>=Layout && fault<=ReadClock) assert(indexOf(Select)<0 && indexOf(ReadClock)>=0);
        if (indexOf(Select)>=0) {
            assert(indexOf(Restore)>indexOf(Select));
            assert(indexOf(IdleCheck)>indexOf(Restore));
        }
        if (indexOf(OpenPlayback)>=0 && fault!=OpenPlayback) {
            assert(indexOf(ClosePlayback)>indexOf(OpenPlayback));
            assert(indexOf(ClosePlayback)<indexOf(Restore));
        }
        if (fault>=Layout && fault<Send) assert(indexOf(Send)<0);
    }
}
static int decode(const uint8_t *p) {
    int v=p[0]+256*p[1]+65536*p[2];
    return v>=0x800000?v-0x1000000:v;
}
// Live descriptor length and interface offsets measured on the Switch.
// Synthetic video padding, standard UAC2 descriptors and a non-TLV HID tail.
static void hidTail(void) {
    uint8_t b[1872]={9,2,0x50,7,10,1,0,128,0};
    for (unsigned i=9;i<754;i+=5) b[i]=5;
    const uint8_t audio[]={
        9,4,2,0,1,1,1,32,0, 9,36,1,0,2,8,111,0,1,
        17,36,2,1,1,1,0,41,2,3,0,0,0,0,0,0,0,
        14,36,6,21,1,15,0,0,0,0,0,0,0,0,
        12,36,3,16,1,3,0,21,41,0,0,0,
        17,36,2,11,1,2,0,42,1,0,0,0,0,0,0,0,0,
        14,36,6,26,11,15,0,0,0,0,0,0,0,0,
        12,36,3,6,1,1,0,26,42,0,0,0,
        8,36,10,41,7,7,1,0, 8,36,10,42,5,7,6,0,
        7,5,0x83,3,6,0,7,
        9,4,3,0,0,1,2,32,0, 9,4,3,1,1,1,2,32,0,
        16,36,1,6,1,1,1,0,0,0,1,0,0,0,0,0,
        6,36,2,1,3,24, 7,5,0x85,13,32,1,4, 8,37,1,0,0,1,144,1,
        9,4,4,0,0,1,2,32,0, 9,4,4,1,1,1,2,32,0,
        16,36,1,1,1,1,1,0,0,0,2,3,0,0,0,0,
        6,36,2,1,3,24, 7,5,2,13,64,2,4, 8,37,1,0,0,1,144,1,
    };
    assert(sizeof(audio)==991-754);
    memcpy(b+754,audio,sizeof(audio));
    memcpy(b+991,(uint8_t[]){9,4,5,0,1,3,0,0,0,6,33,17,1,0,1,1,133},17);
    assert(speakerLayout(b,sizeof(b)));
    FormatSet fs;
    assert(parseFormats(b,sizeof(b),4,&fs) && fs.n==1 && knownFormat(fs.v[0]));
    for (size_t n=0;n<sizeof(b);n++) assert(!speakerLayout(b,n));
    unsigned bad[]={4,5,754,756,779,881,890,936,945,954,964,970,974,975,976,978,979,982,983,991,992,993,994,996};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        b[bad[i]]^=1;
        assert(!speakerLayout(b,sizeof(b)));
        b[bad[i]]^=1;
    }
    for (unsigned i=754;i<1000;i++) {
        uint8_t old=b[i];
        for (unsigned j=0;j<256;j++) { b[i]=j; (void)speakerLayout(b,sizeof(b)); }
        b[i]=old;
    }
    b[874]=62;assert(!speakerLayout(b,sizeof(b)));b[874]=7;
    b[983]=9;assert(!speakerLayout(b,sizeof(b)));
}
int main(void) {
    hidTail();
    recovery();
    assert(!framePace(10,10,16) && !framePace(1,128,16));
    assert(framePace(2042,10,16) && framePace(11,28,16));
    assert(!framePace(2048,16,16) && !framePace(30,46,80));
    for (unsigned first=0;first<2048;first++) {
        unsigned start=scheduledFrame(first,0);
        assert(start<2048 && ((start-first)&2047)==16);
        for(unsigned ms=1;ms<SpeakerDuration;ms++) {
            unsigned frame=scheduledFrame(first,ms);
            assert(frame<2048 && ((frame-start)&2047)==ms);
        }
    }
    uint8_t cfg[]={
        9,2,90,0,2,1,0,0x80,0,
        9,4,2,0,1,1,1,32,0,
        17,36,2,1,1,1,0,41,2,3,0,0,0,0,0,0,0,
        8,36,10,41,7,7,1,0,
        9,4,4,0,0,1,2,32,0,
        9,4,4,1,1,1,2,32,0,
        16,36,1,1,1,1,1,0,0,0,2,3,0,0,0,0,
        6,36,2,1,3,24,7,5,2,13,64,2,4};
    assert(speakerLayout(cfg,sizeof(cfg)));
    // The installed 0.3.0 probe logged a cached 1116 and a live 1872.
    uint8_t live[1872]={9,2,0x50,7,10,1,0,128,0};
    memcpy(live+9,cfg+9,sizeof(cfg)-9);
    for (size_t i=sizeof(cfg);i<sizeof(live);i+=2) { live[i]=2;live[i+1]=255; }
    assert(descriptorLength(live,9)==1872);
    assert(!sameHeader(live,live,1116));
    assert(sameHeader(live,live,1872) && speakerLayout(live,1872));
    live[1006]=1;live[1007]=133;
    assert(!speakerLayout(live,1872));
    uint8_t header[9];memcpy(header,live,9);header[4]++;
    assert(!sameHeader(header,live,1872));
    header[5]=2;assert(!descriptorLength(header,9));
    header[5]=1;header[3]=0x21;assert(!descriptorLength(header,9));
    assert(!descriptorLength(live,8));
    for(unsigned i=0;i<65536;i++) {
        header[2]=i;header[3]=i>>8;
        assert(descriptorLength(header,9)==(i>=9 && i<=8192?i:0));
    }
    for(unsigned i=0;i<sizeof(cfg);i++) assert(!speakerLayout(cfg,i));
    cfg[25]++;assert(!speakerLayout(cfg,sizeof(cfg)));cfg[25]--;
    cfg[46]++;assert(!speakerLayout(cfg,sizeof(cfg)));cfg[46]--;
    cfg[64]++;assert(!speakerLayout(cfg,sizeof(cfg)));cfg[64]--;
    cfg[86]=5;assert(!speakerLayout(cfg,sizeof(cfg)));
    Slot slots[QueueDepth]={0};
    slots[2]=(Slot){.busy=true,.tag=19,.id=0,.bytes=288};
    assert(!completePacket(slots,0,20,288,288));
    assert(!completePacket(slots,0,19,288,287));
    assert(!completePacket(slots,0,19,289,288));
    assert(!completePacket(slots,2,19,288,288));
    assert(completePacket(slots,0,19,288,288));
    assert(!completePacket(slots,0,19,288,288));
    assert(!rateOK(0) && !rateOK(192000) && !rateOK(22050));
    assert(!rateOK(48001));
    Candidate c={.vid=0x05ac,.pid=0x1114,.cls=1,.sub=2,.protocol=32,.cfg=1,.num=4,.device=4};
    assert(speakerInterface(c,4,4));
    c.num=3;assert(!speakerInterface(c,4,3));
    c.num=2;c.sub=1;assert(speakerInterface(c,4,2));
    assert(!speakerInterface(c,4,4) && !speakerInterface(c,5,2));
    c.alt=1;assert(!speakerInterface(c,4,2));
    Format f={.alt=1,.channels=2,.slot=3,.bits=24,.out=2,.packet=576,.interval=4,.pcm=true};
    assert(knownFormat(f));
    f.bits=16;assert(!knownFormat(f)); f.bits=24;
    f.channels=1;assert(!knownFormat(f));f.channels=2;
    f.out=0x82;assert(!knownFormat(f));f.out=2;
    f.slot=4;assert(!knownFormat(f));f.slot=3;
    f.interval=3;assert(!knownFormat(f));
    uint8_t buf[577];
    unsigned rates[]={44100,48000,88200,96000};
    assert(!packetPCM(buf,0,0) && !packetPCM(buf,48000,SpeakerDuration));
    for(unsigned i=0;i<4;i++) {
        unsigned count=0,loud[2]={0};
        for(unsigned j=0;j<SpeakerDuration;j++) {
            memset(buf,0x5a,sizeof(buf));
            unsigned bytes=packetPCM(buf,rates[i],j);
            assert(bytes>=264 && bytes<=576 && !(bytes%6) && buf[bytes]==0x5a);
            count+=bytes/6;
            for(unsigned k=0;k<bytes;k+=3) {
                int v=decode(buf+k);
                assert(v>=-170000 && v<=170000);
                if(v) {assert((k/3)%2==(j>=SpeakerDuration/2)); loud[(k/3)%2]++;}
                if (j<10 || j>SpeakerDuration-10) assert(!v);
            }
        }
        assert(loud[0]>6000 && loud[1]>6000 && count==SpeakerDuration*rates[i]/1000);
    }
    puts("Passed speaker opt-in, failure recovery, interface, format, clock, stereo PCM and amplitude tests.");
}
