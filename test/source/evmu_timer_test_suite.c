#include "evmu_timer_test_suite.h"
#include <gimbal/test/gimbal_test_macros.h>
#include <evmu/hw/evmu_address_space.h>
#include <evmu/hw/evmu_device.h>
#include <evmu/hw/evmu_isa.h>
#include <evmu/hw/evmu_sfr.h>
#include "../../lib/source/hw/evmu_cpu_.h"

#define GBL_SELF_TYPE EvmuTimerTestSuite

GBL_TEST_FIXTURE {
    EvmuDevice* pDevice;
    EvmuRam* pRam;
};

GBL_TEST_INIT() {
    pFixture->pDevice = GBL_OBJECT_NEW(EvmuDevice);
    pFixture->pRam = pFixture->pDevice->pRam;
    GBL_TEST_CASE_END;
}

GBL_TEST_FINAL() {
    GBL_UNREF(pFixture->pDevice);
    GBL_TEST_CASE_END;
}

static void stepTimers_(EvmuDevice* pDevice, unsigned cycles) {
    EvmuCpu_* pCpu = EVMU_CPU_(pDevice->pCpu);
    pCpu->curInstr.encoded.bytes[EVMU_INSTRUCTION_BYTE_OPCODE] = EVMU_OPCODE_NOP;
    pCpu->curInstr.pFormat = EvmuIsa_format(EVMU_OPCODE_NOP);

    for(unsigned i = 0; i < cycles; ++i)
        EvmuTimers_update(pDevice->pTimers);
}

GBL_TEST_CASE(timer1LongModeClockRates) {
    // Sample T1L four machine cycles apart in both clock modes.
    const struct {
        EvmuWord control;
        EvmuWord first;
        EvmuWord second;
    } cases[] = {
        { 0xe0, 0x31, 0x35 },
        { 0x60, 0x32, 0x3a },
    };

    for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, 0x00);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1LR, 0x30);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1HR, 0x25);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, cases[i].control);

        stepTimers_(pFixture->pDevice, 2);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1L), cases[i].first);

        stepTimers_(pFixture->pDevice, 4);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1L), cases[i].second);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1H), 0x25);
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timer1LongModeRunningReload) {
    // In either clock mode, T1H advances once per low wrap and takes
    // the new reload value when the high count overflows.
    const EvmuWord controls[] = { 0xe0, 0x60 };
    const EvmuWord lowOverflow = EVMU_SFR_T1CNT_T1LOVF_MASK;
    const EvmuWord bothOverflow = lowOverflow | EVMU_SFR_T1CNT_T1HOVF_MASK;

    for(size_t i = 0; i < GBL_COUNT_OF(controls); ++i) {
        const EvmuWord control = controls[i];
        const unsigned ticksPerCycle = (control & EVMU_SFR_T1CNT_T1HRUN_MASK)? 1u : 2u;

        for(unsigned clearLowOverflow = 0; clearLowOverflow < 2; ++clearLowOverflow) {
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, 0x00);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1LR, 0xc0);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1HR, 0xfe);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, control);
            stepTimers_(pFixture->pDevice, 2);

            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1LR, 0x40);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1HR, 0x73);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1L), 0xc0 + ticksPerCycle);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1H), 0xfe);

            stepTimers_(pFixture->pDevice, 0x40 / ticksPerCycle - 1);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1L), 0x40);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1H), 0xff);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT), control | lowOverflow);

            if(clearLowOverflow)
                EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, control);
            stepTimers_(pFixture->pDevice, 0xc0 / ticksPerCycle - 1);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1H), 0xff);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT),
                             control | (clearLowOverflow? 0 : lowOverflow));

            stepTimers_(pFixture->pDevice, 1);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1L), 0x40);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1H), 0x73);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT), control | bothOverflow);
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timer1LongModeLowRunGate) {
    const EvmuWord controls[] = { 0xe0, 0x60 };
    const EvmuWord lowRun = EVMU_SFR_T1CNT_T1LRUN_MASK;
    const EvmuWord lowOverflow = EVMU_SFR_T1CNT_T1LOVF_MASK;

    for(size_t i = 0; i < GBL_COUNT_OF(controls); ++i) {
        const EvmuWord control = controls[i];
        const EvmuWord stopped = control & ~lowRun;
        const unsigned period = (control & EVMU_SFR_T1CNT_T1HRUN_MASK)? 32u : 16u;

        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, 0);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1LR, 0xe0);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1HR, 0xfe);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, control);
        stepTimers_(pFixture->pDevice, period + 1);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1H), 0xff);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT), control | lowOverflow);

        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, stopped | lowOverflow);
        stepTimers_(pFixture->pDevice, 18);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1L), 0xe0);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1H), 0xfe);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT), stopped | lowOverflow);

        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, control | lowOverflow);
        stepTimers_(pFixture->pDevice, period + 1);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1H), 0xff);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT), control | lowOverflow);
    }

    // Bit 7 still starts the independent high counter in split mode.
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, 0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, 0x80);
    stepTimers_(pFixture->pDevice, 4);
    GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1L), 0xe0);
    GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1H), 0xff);
    GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT), 0x88);

    GBL_TEST_CASE_END;
}

GBL_TEST_REGISTER(timer1LongModeClockRates,
                  timer1LongModeRunningReload,
                  timer1LongModeLowRunGate);
