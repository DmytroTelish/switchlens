// SPDX-License-Identifier: GPL-2.0-or-later
#include "observe.h"
#include <assert.h>

static Trace trace;
int main(void) {
    assert(!strcmp(os_data(1),chip_data(0x4680)));
    assert(!strcmp(os_data(2),chip_data(0x4580)));
    assert(!strcmp(chip_data(0x0200),"detached"));
    assert(!strcmp(power_role(1),"sink") && !strcmp(power_role(2),"source"));
    uint8_t raw[29]={4,0x2c,0x91,0x01,0x02};
    assert(valid_caps(raw) && le32(raw+1)==0x0201912c);
    for (int i=0; i<256; ++i) {
        raw[0]=i;
        assert(valid_caps(raw)==(i>=4 && i<=28 && !(i%4)));
    }
    raw[0]=4; raw[4]=0xc0;
    assert(!valid_caps(raw));
    raw[4]=0; raw[2]=0;
    assert(!valid_caps(raw));

    Snapshot s={.status=0x4580,.data=2,.caps_rc=Skipped};
    record(&trace,0,&s);
    record(&trace,250,&s);
    assert(trace.count==1);
    s.status=0x4680;
    record(&trace,500,&s);
    record(&trace,1500,&s);
    assert(trace.count==3);
    for (int i=0;i<History;++i) record(&trace,2500+i*1000,&s);
    assert(trace.count==History+3);
    FILE *file=tmpfile();
    assert(file && write_trace(file,&trace,0x170600));
    rewind(file);
    char line[512];
    unsigned rows=0;
    while (fgets(line,sizeof(line),file)) {
        unsigned commas=0;
        for(char *p=line;*p;++p) commas+=*p==',';
        assert(commas==36);
        if (rows==1) assert(strstr(line,"23.6.0,2500,")==line && strstr(line,",7fffffff,"));
        rows++;
    }
    assert(rows==History+1);
    fclose(file);
    puts("Passed role decoding, PDO bounds, trace rollover and CSV layout.");
}
