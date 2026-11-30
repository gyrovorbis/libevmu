#include "evmu_pic_test_suite.h"
#include <evmu/hw/evmu_address_space.h>
#include <evmu/hw/evmu_device.h>
#include <evmu/hw/evmu_pic.h>
#include <evmu/hw/evmu_sfr.h>
#include <gimbal/test/gimbal_test_macros.h>

#define GBL_SELF_TYPE EvmuPicTestSuite

GBL_TEST_FIXTURE {
    EvmuDevice* pDevice;
};

GBL_TEST_INIT() {
    pFixture->pDevice = GBL_OBJECT_NEW(EvmuDevice);
    GBL_TEST_CASE_END;
}

GBL_TEST_FINAL() {
    GBL_UNREF(pFixture->pDevice);
    GBL_TEST_CASE_END;
}

static void resetInterruptProbe_(EvmuDevice* pDevice) {
    EvmuIBehavior_reset(EVMU_IBEHAVIOR(pDevice));
    EvmuRam_writeData(pDevice->pRam, EVMU_ADDRESS_SFR_BTCR, 0);
    EvmuRam_writeData(pDevice->pRam, EVMU_ADDRESS_SFR_IE, 0);
    EvmuRam_writeData(pDevice->pRam, EVMU_ADDRESS_SFR_IP, 0);
    EvmuRam_writeData(pDevice->pRam, EVMU_ADDRESS_SFR_T0CNT, 0);
    EvmuRam_writeData(pDevice->pRam, EVMU_ADDRESS_SFR_T1CNT, 0);
    EvmuRam_writeData(pDevice->pRam, EVMU_ADDRESS_SFR_SP, 0x7f);
    EvmuCpu_setPc(pDevice->pCpu, 0x0200);
}

static GblBool waitForFlags_(EvmuDevice* pDevice, EvmuAddress addr, EvmuWord flags) {
    for(unsigned i = 0; i < 512; ++i) {
        EvmuTimers_update(pDevice->pTimers);
        if((EvmuRam_readData(pDevice->pRam, addr) & flags) == flags)
            return GBL_TRUE;
    }
    return GBL_FALSE;
}

static GblBool pollInterrupt_(EvmuPic* pPic) {
    // Permit the existing post-RETI acceptance delay. The hardware rows
    // establish delivery and vector order independently of exact latency.
    return EvmuPic_update(pPic) || EvmuPic_update(pPic);
}

GBL_TEST_CASE(timer0HighInterruptMasks) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuPic* pPic = pDevice->pPic;
    const EvmuDecodedInstruction reti = { .opcode = EVMU_OPCODE_RETI };
    const EvmuWord masterEnable = EVMU_SFR_IE_IE7_MASK;
    const EvmuWord highEnable = EVMU_SFR_T0CNT_T0HIE_MASK;
    const EvmuWord highFlag = EVMU_SFR_T0CNT_P0HOVF_MASK;
    const EvmuWord running = EVMU_SFR_T0CNT_P0LONG_MASK |
                             EVMU_SFR_T0CNT_P0LRUN_MASK |
                             EVMU_SFR_T0CNT_P0HRUN_MASK;
    // Physical VMU experiment 0080 cases 01–07. Overflow a 16-bit
    // counter from FFFC while one or both interrupt gates are closed.
    const struct {
        EvmuWord initialMaster;
        EvmuWord initialLocal;
        GblBool clearBeforeUnmask;
        GblBool localFirst;
        unsigned entries;
    } cases[] = {
        { 0,            highEnable, 0, 0, 1 },
        { masterEnable, 0,          0, 0, 1 },
        { 0,            highEnable, 1, 0, 0 },
        { masterEnable, 0,          1, 0, 0 },
        { 0,            0,          0, 0, 1 },
        { 0,            0,          0, 1, 1 },
        { 0,            highEnable, 0, 0, 3 },
    };

    for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        resetInterruptProbe_(pDevice);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, cases[i].initialMaster);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0PRR, 0xc0);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0LR, 0xfc);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0HR, 0xff);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0CNT, running | cases[i].initialLocal);
        GBL_TEST_VERIFY(waitForFlags_(pDevice, EVMU_ADDRESS_SFR_T0CNT, highFlag));
        GBL_TEST_VERIFY(!EvmuPic_update(pPic));

        EvmuWord t0cnt = EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0CNT);
        if(cases[i].clearBeforeUnmask) {
            t0cnt &= ~highFlag;
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0CNT, t0cnt);
        }
        if(!cases[i].localFirst)
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, masterEnable);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0CNT, t0cnt | highEnable);
        if(cases[i].localFirst)
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, masterEnable);

        unsigned entries = 0;
        for(; entries < 4 && pollInterrupt_(pPic); ) {
            ++entries;
            GBL_TEST_COMPARE(EvmuCpu_pc(pDevice->pCpu), EVMU_ISR_ADDR_T0H);
            // Case 07 leaves the flag set for the first two returns. No
            // further timer update is needed to cause those new entries.
            if(entries >= cases[i].entries) {
                t0cnt = EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0CNT);
                EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0CNT, t0cnt & ~highFlag);
            }
            GBL_TEST_CALL(EvmuCpu_execute(pDevice->pCpu, &reti));
        }
        GBL_TEST_COMPARE(entries, cases[i].entries);
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timerInterruptArbitration) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuPic* pPic = pDevice->pPic;
    const EvmuWord t0High = EVMU_SFR_IP_T0H_MASK;
    const EvmuWord t1High = EVMU_SFR_IP_T1_MASK;
    const EvmuWord priorities[] = { 0, t0High, t1High, t0High | t1High };
    // Physical VMU experiment 0081 cases 0–7. The pre-gate controls were
    // EE and 43, respectively. The first source to set its flag varied.
    const EvmuAddress addresses[] = { EVMU_ADDRESS_SFR_T0CNT, EVMU_ADDRESS_SFR_T1CNT };
    const EvmuWord running[] = { 0xe4, 0x41 };
    const EvmuWord flags[] = { EVMU_SFR_T0CNT_P0HOVF_MASK, EVMU_SFR_T1CNT_T1LOVF_MASK };

    for(size_t i = 0; i < sizeof(priorities) / sizeof(priorities[0]); ++i) {
        for(unsigned first = 0; first < 2; ++first) {
            resetInterruptProbe_(pDevice);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IP, priorities[i]);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0PRR, 0xff);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0LR, 0x80);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0HR, 0xff);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1LR, 0x80);

            for(unsigned source = 0; source < 2; ++source) {
                const unsigned index = first ^ source;
                EvmuRam_writeData(pRam, addresses[index], running[index]);
                GBL_TEST_VERIFY(waitForFlags_(pDevice, addresses[index], flags[index]));
                GBL_TEST_VERIFY(!EvmuPic_update(pPic));
            }
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0CNT), 0xee);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T1CNT), 0x43);
            GBL_TEST_COMPARE(EvmuPic_irqsActiveDepth(pPic), 0);

            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
            GBL_TEST_VERIFY(pollInterrupt_(pPic));
            GBL_TEST_COMPARE(EvmuCpu_pc(pDevice->pCpu),
                             priorities[i] == t1High ? EVMU_ISR_ADDR_T1 : EVMU_ISR_ADDR_T0H);
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timer1SharedVectorReentry) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuPic* pPic = pDevice->pPic;
    const EvmuDecodedInstruction reti = { .opcode = EVMU_OPCODE_RETI };
    const EvmuWord control = EVMU_SFR_T1CNT_T1LIE_MASK | EVMU_SFR_T1CNT_T1HIE_MASK;
    const EvmuWord flags = EVMU_SFR_T1CNT_T1LOVF_MASK | EVMU_SFR_T1CNT_T1HOVF_MASK;
    const EvmuWord firstFlag[] = { EVMU_SFR_T1CNT_T1LOVF_MASK, EVMU_SFR_T1CNT_T1HOVF_MASK };

    // Physical VMU experiment 0081 cases 14–15. Natural overflows leave
    // both flags pending, then both counters stop. The hardware reads
    // 0F -> 0D -> 05 when acknowledging low first, or 0F -> 07 -> 05
    // when acknowledging high first.
    for(size_t i = 0; i < sizeof(firstFlag) / sizeof(firstFlag[0]); ++i) {
        resetInterruptProbe_(pDevice);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1LR, 0x80);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1HR, 0x40);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, control |
                         EVMU_SFR_T1CNT_T1LRUN_MASK | EVMU_SFR_T1CNT_T1HRUN_MASK);
        GBL_TEST_VERIFY(waitForFlags_(pDevice, EVMU_ADDRESS_SFR_T1CNT, flags));
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, control | flags);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
        GBL_TEST_VERIFY(pollInterrupt_(pPic));
        GBL_TEST_COMPARE(EvmuCpu_pc(pDevice->pCpu), EVMU_ISR_ADDR_T1);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T1CNT), 0x0f);

        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, control | (flags & ~firstFlag[i]));
        GBL_TEST_CALL(EvmuCpu_execute(pDevice->pCpu, &reti));
        GBL_TEST_VERIFY(pollInterrupt_(pPic));
        GBL_TEST_COMPARE(EvmuCpu_pc(pDevice->pCpu), EVMU_ISR_ADDR_T1);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T1CNT), i == 0 ? 0x0d : 0x07);

        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, control);
        GBL_TEST_CALL(EvmuCpu_execute(pDevice->pCpu, &reti));
        GBL_TEST_VERIFY(!pollInterrupt_(pPic));
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T1CNT), 0x05);
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_REGISTER(timer0HighInterruptMasks,
                  timerInterruptArbitration,
                  timer1SharedVectorReentry);
