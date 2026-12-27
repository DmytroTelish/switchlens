// SPDX-License-Identifier: GPL-2.0-or-later
// Shared foreground adapter for the two standalone DP tests.
#pragma once
#include <switch.h>
#include "link_test.h"

static void note(const Port *p, LinkAction action, Result rc, const uint8_t *caps);
static LinkTest test;
static I2cSession chip;
static Service pm;
static Result service_rc;
static uint64_t start_ms;
static uint64_t clockMs(void) { return armTicksToNs(armGetSystemTick())/1000000; }

static Result readReg(uint8_t reg, uint8_t *out, uint8_t n) {
    // Do not read the shared alert register. The OS owns its interrupts.
    if (!((n==2 && (reg==3 || reg==0x18)) || (n==5 && reg==0x50))) return Skipped;
    const uint8_t list[]={0x40,1,reg,0xc1,n};
    return i2csessionExecuteCommandList(&chip,out,n,list,sizeof(list));
}

static Port sample(void) {
    Port p={.rc=service_rc};
    if (p.rc) return p;
    p.mode=appletGetOperationMode();
    u8 cradle=0, b[2]={0};
    p.rc=appletGetCradleStatus(&cradle);
    if (p.rc) return p;
    p.cradle=cradle;
    p.rc=serviceDispatch(&pm,1,
        .buffer_attrs={ SfBufferAttr_Out | SfBufferAttr_HipcMapAlias },
        .buffers={ { &p.power, sizeof(p.power) } });
    if (p.rc) return p;
    p.rc=serviceDispatchOut(&pm,3,p.data);
    if (p.rc) return p;
    p.rc=readReg(0x18,b,2);
    if (p.rc) return p;
    p.dp=b[0] | b[1]<<8;
    p.rc=readReg(0x03,b,2);
    if (!p.rc) p.status=b[0] | b[1]<<8;
    return p;
}

uint32_t linkPerform(LinkAction action, uint8_t bytes[5], uint8_t pin) {
    // Recheck the host and plug side at every operation. Only the three
    // automatic DP commands and a validated C/D configuration can be sent.
    static const u8 enter[]={0x05,0x31,0x31};
    static const u8 configure[]={0x05,0x36,0x36};
    static const u8 leave[]={0x05,0x3b,0x3b};
    const u8 cfg[]={0x60,4,6,pin,0,0};
    Port p=sample();
    Result rc=Skipped;
    if (!linkCanAct(&test,&p,action,pin) || clockMs()-start_ms-test.last_tick > 500) {
        test.interrupted=true;
        goto finish;
    }
    switch (action) {
        case ReadBefore: case ReadCaps: case ConfirmCaps:
            rc=readReg(0x50,bytes,5);
            break;
        case Enter:
            rc=i2csessionSendAuto(&chip,enter,sizeof(enter),I2cTransactionOption_All);
            break;
        case SetPins:
            rc=i2csessionSendAuto(&chip,cfg,sizeof(cfg),I2cTransactionOption_All);
            break;
        case Configure:
            rc=i2csessionSendAuto(&chip,configure,sizeof(configure),I2cTransactionOption_All);
            break;
        case ExitDP:
            rc=i2csessionSendAuto(&chip,leave,sizeof(leave),I2cTransactionOption_All);
            break;
        default: break;
    }
finish:
    note(&p,action,rc,action==ReadBefore ? NULL : bytes);
    return rc;
}
