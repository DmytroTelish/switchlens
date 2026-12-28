// SPDX-License-Identifier: GPL-2.0-or-later
#include "gate.h"
#include <assert.h>
int main(void) {
    assert(!stopOnPower(0,0));
    for (unsigned n=1;n<=7;n++) assert(stopOnPower(0,n));
    assert(stopOnPower(1,0));
    Status s={.magic=STUDIO_MAGIC,.tick=1000,.mode=1,.policy=2,.match=1,.stream=1,
        .stage=Playing,.data=1,.protocol=32,.role=1,.dp=0x808a};
    assert(soundLive(&s,7999,1));
    s.dp=0x818a; s.role=2;
    assert(soundLive(&s,1000,1));
    assert(!soundLive(&s,8000,1) && !soundLive(&s,999,1));
    assert(!soundLive(&s,1500,0) && !soundLive(&s,1500,-1));
    uint32_t *invalid[]={&s.magic,&s.stage,&s.data,&s.mode,&s.policy,&s.protocol,&s.role,
        &s.dp,&s.match,&s.stream,&s.init_rc,&s.usb_rc,&s.power_rc,&s.policy_rc};
    for (unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++) {
        uint32_t old=*invalid[i];
        *invalid[i]=0xffffffff;
        assert(!soundLive(&s,1001,1));
        *invalid[i]=old;
    }
    puts("Sound grant rejected stale, unavailable, inactive and conflicting video states.");
}
