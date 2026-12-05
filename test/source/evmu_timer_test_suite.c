#include "evmu_timer_test_suite.h"
#include <gimbal/test/gimbal_test_macros.h>
#include <evmu/hw/evmu_address_space.h>
#include <evmu/hw/evmu_device.h>
#include <evmu/hw/evmu_flash.h>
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

GBL_TEST_CASE(timer0LongModeRunGates) {
    const struct {
        EvmuWord control;
        EvmuWord highSeed;
        EvmuWord low;
        EvmuWord high;
        EvmuWord flags;
    } cases[] = {
        { 0x20, 0xff, 0xfc, 0xff, 0 },
        { 0xa0, 0x52, 0xfc, 0x52, 0 },
        { 0xa0, 0xff, 0xfc, 0xff, 0 },
        { 0x60, 0x52, 0x00, 0x52, 0 },
        { 0x60, 0xff, 0xfc, 0xff, EVMU_SFR_T0CNT_T0LOVF_MASK },
        { 0xe0, 0x52, 0x00, 0x53, 0 },
        { 0xe0, 0xff, 0xfc, 0xff, EVMU_SFR_T0CNT_T0LOVF_MASK | EVMU_SFR_T0CNT_P0HOVF_MASK },
    };

    for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0CNT, 0);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0PRR, 0xff);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0LR, 0xfc);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0HR, cases[i].highSeed);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0CNT, cases[i].control);

        // Sample one divider tick before and after the first low wrap.
        stepTimers_(pFixture->pDevice, 4);
        const EvmuWord before = cases[i].control & EVMU_SFR_T0CNT_P0LRUN_MASK ? 0xff : 0xfc;
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T0L), before);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T0H), cases[i].highSeed);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T0CNT), cases[i].control);

        stepTimers_(pFixture->pDevice, 1);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T0L), cases[i].low);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T0H), cases[i].high);
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T0CNT),
                         cases[i].control | cases[i].flags);
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timer0QuietExternalClock) {
    const EvmuWord external = EVMU_SFR_T0CNT_P0LEXT_MASK;
    const EvmuWord split =
        EVMU_SFR_T0CNT_P0LRUN_MASK | EVMU_SFR_T0CNT_P0HRUN_MASK;
    const EvmuWord chained = split | EVMU_SFR_T0CNT_P0LONG_MASK;
    const EvmuWord bt1 = EVMU_SFR_BTCR_INT1_SRC_MASK;
    const struct {
        EvmuWord control;
        EvmuWord lowReload;
        EvmuWord highReload;
        EvmuWord heldLow;
        EvmuWord firstHigh;
        EvmuWord secondHigh;
        EvmuWord resumedHigh;
        EvmuWord laterLow;
        EvmuWord laterHigh;
        EvmuWord laterFlags;
    } cases[] = {
        { split,   0x28, 0x62, 0x2c, 0x68, 0x6b, 0x82, 0x31, 0x86, 0 },
        { chained, 0xf7, 0x52, 0xfb, 0x52, 0x52, 0x52, 0x00, 0x53, 0 },
        { chained, 0xf7, 0xff, 0xfb, 0xff, 0xff, 0xff, 0xf7, 0xff,
          EVMU_SFR_T0CNT_T0LOVF_MASK | EVMU_SFR_T0CNT_P0HOVF_MASK },
    };

    EvmuRam* pRam = pFixture->pRam;
    EvmuDevice* pDevice = pFixture->pDevice;
    for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0CNT, 0);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_BTCR, 0);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_ISL, 0xf0);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0PRR, 0xfc);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0LR, cases[i].lowReload);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0HR, cases[i].highReload);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_BTCR, EVMU_SFR_BTCR_OP_CTRL_MASK);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0CNT, cases[i].control);

        stepTimers_(pDevice, 18);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0L), cases[i].heldLow);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0CNT, cases[i].control | external);
        stepTimers_(pDevice, 8);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0L), cases[i].heldLow);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0H), cases[i].firstHigh);
        stepTimers_(pDevice, 12);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0L), cases[i].heldLow);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0H), cases[i].secondHigh);

        // Reconnect with one cycle left to the 32nd prescaler edge.
        stepTimers_(pDevice, 89);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0CNT), cases[i].control | external);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_BTCR) & bt1, 0);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0CNT, cases[i].control);
        stepTimers_(pDevice, 1);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_BTCR) & bt1, bt1);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0L), cases[i].heldLow + 1);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0H), cases[i].resumedHigh);

        stepTimers_(pDevice, 16);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0L), cases[i].laterLow);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0H), cases[i].laterHigh);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0CNT),
                         cases[i].control | cases[i].laterFlags);
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timer0PrescalerRunsWhileStopped) {
    const EvmuWord restartSamples[][6] = {
        { 0x30, 0x30, 0x30, 0x31, 0x31, 0x31 },
        { 0x30, 0x30, 0x30, 0x31, 0x31, 0x31 },
        { 0x30, 0x30, 0x31, 0x31, 0x31, 0x31 },
        { 0x30, 0x30, 0x31, 0x31, 0x31, 0x31 },
        { 0x30, 0x31, 0x31, 0x31, 0x31, 0x32 },
        { 0x30, 0x31, 0x31, 0x31, 0x31, 0x32 },
        { 0x31, 0x31, 0x31, 0x31, 0x32, 0x32 },
        { 0x30, 0x30, 0x30, 0x30, 0x31, 0x31 },
    };
    const EvmuWord rewriteSamples[] = { 0x30, 0x30, 0x31, 0x31, 0x31, 0x31 };

    for(unsigned rewrite = 0; rewrite < 2; ++rewrite) {
        for(unsigned gap = 0; gap < GBL_COUNT_OF(restartSamples); ++gap) {
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0CNT, 0);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0LR, 0x30);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0PRR, 0xf8);
            stepTimers_(pFixture->pDevice, gap);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T0L), 0x30);

            if(rewrite) {
                EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0PRR, 0xf8);
                stepTimers_(pFixture->pDevice, 3);
            }

            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0CNT, 0x40);
            // Include the startup cycle before the first of the two-cycle reads.
            stepTimers_(pFixture->pDevice, 1);
            const EvmuWord* pExpected = rewrite ? rewriteSamples : restartSamples[gap];
            for(unsigned sample = 0; sample < GBL_COUNT_OF(rewriteSamples); ++sample) {
                stepTimers_(pFixture->pDevice, sample ? 2 : 1);
                GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_T0L), pExpected[sample]);
            }
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(baseTimerSharesTimer0Prescaler) {
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0CNT, 0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0PRR, 0xfd);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_ISL, 0xf0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR, 0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR, EVMU_SFR_BTCR_OP_CTRL_MASK);

    // BT1 needs 32 divider edges. The unchanged select preserves the phase.
    stepTimers_(pFixture->pDevice, 95);
    GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR) &
                     EVMU_SFR_BTCR_INT1_SRC_MASK, 0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_ISL, 0xf0);
    stepTimers_(pFixture->pDevice, 1);
    GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR) &
                     EVMU_SFR_BTCR_INT1_SRC_MASK, EVMU_SFR_BTCR_INT1_SRC_MASK);

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(baseTimerReadSamplesAtInstructionStart) {
    const struct {
        EvmuWord bytes[3];
        size_t length;
        unsigned nextWhenClear;
        unsigned nextWhenSet;
    } cases[] = {
        { { EVMU_OPCODE_LD | 1,       0x7f, 0 }, 2, 2, 2 }, // LD BTCR
        { { EVMU_OPCODE_BP | 0x13,    0x7f, 1 }, 3, 3, 4 }, // BP BTCR,3,+1
        { { EVMU_OPCODE_BN | 0x13,    0x7f, 1 }, 3, 4, 3 }, // BN BTCR,3,+1
    };
    EvmuCpu* pCpu = pFixture->pDevice->pCpu;
    const EvmuWord run = EVMU_SFR_BTCR_OP_CTRL_MASK;
    const EvmuWord bt1 = EVMU_SFR_BTCR_INT1_SRC_MASK;

    EvmuRam_setProgramSrc(pFixture->pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_IE, 0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_ISL, 0xd0);
    for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
        size_t length = cases[i].length;
        GBL_CTX_VERIFY_CALL(EvmuFlash_writeBytes(pFixture->pDevice->pFlash, 0, cases[i].bytes, &length));

        for(unsigned setBeforeRead = 0; setBeforeRead < 2; ++setBeforeRead) {
            stepTimers_(pFixture->pDevice, 0);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR, 0);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR, run);
            stepTimers_(pFixture->pDevice, 32 + setBeforeRead);
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR),
                             run | (setBeforeRead ? bt1 : 0));

            EvmuCpu_setPc(pCpu, 0);
            GBL_CTX_VERIFY_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pCpu), 1));

            // The flag can rise while the instruction runs without changing
            // the operand it read at the start.
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR), run | bt1);
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu),
                             setBeforeRead ? cases[i].nextWhenSet : cases[i].nextWhenClear);
            if(cases[i].length == 2)
                GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_ACC),
                                 run | (setBeforeRead ? bt1 : 0));
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(baseTimerLivePeriodWriteDetectsFallingTap) {
    const struct {
        EvmuWord initial;
        EvmuWord instruction;
        unsigned countBeforeWrite;
        EvmuWord expected;
    } cases[] = {
        { 0x40, EVMU_OPCODE_SET1, 15, 0x50 },
        { 0x40, EVMU_OPCODE_SET1, 16, 0x58 },
        { 0x60, EVMU_OPCODE_SET1, 255, 0x70 },
        { 0x60, EVMU_OPCODE_SET1, 256, 0x78 },
        { 0x50, EVMU_OPCODE_SET1, 64, 0x50 }, // same selection
        { 0x50, EVMU_OPCODE_CLR1, 64, 0x48 }, // high tap to low tap
        { 0x50, EVMU_OPCODE_CLR1, 80, 0x40 }, // both taps high
    };
    EvmuCpu* pCpu = pFixture->pDevice->pCpu;

    EvmuRam_setProgramSrc(pFixture->pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_IE, 0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_ISL, 0xd0);
    for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
        // Bit 4 of BTCR at address 0x17f.
        const EvmuWord bytes[] = { cases[i].instruction | 0x14, 0x7f };
        size_t length = sizeof(bytes);
        GBL_CTX_VERIFY_CALL(EvmuFlash_writeBytes(pFixture->pDevice->pFlash, 0, bytes, &length));

        stepTimers_(pFixture->pDevice, 0);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR, 0);
        EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR, cases[i].initial);
        stepTimers_(pFixture->pDevice, cases[i].countBeforeWrite + 1);

        EvmuCpu_setPc(pCpu, 0);
        GBL_CTX_VERIFY_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pCpu), 1));
        GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR), cases[i].expected);
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(baseTimerEdgeSurvivesConcurrentFlagClear) {
    const EvmuWord bytes[] = { EVMU_OPCODE_CLR1 | 0x13, 0x7f }; // CLR1 BTCR,3
    size_t length = sizeof(bytes);
    EvmuCpu* pCpu = pFixture->pDevice->pCpu;
    const EvmuWord run = EVMU_SFR_BTCR_OP_CTRL_MASK;
    const EvmuWord bt1 = EVMU_SFR_BTCR_INT1_SRC_MASK;

    EvmuRam_setProgramSrc(pFixture->pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_IE, 0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_ISL, 0xd0);
    GBL_CTX_VERIFY_CALL(EvmuFlash_writeBytes(pFixture->pDevice->pFlash, 0, bytes, &length));

    for(unsigned count = 30; count <= 32; ++count) {
        for(unsigned setBeforeClear = 0; setBeforeClear < 2; ++setBeforeClear) {
            stepTimers_(pFixture->pDevice, 0);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR, 0);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR, run);
            stepTimers_(pFixture->pDevice, count + 1);
            EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR, run | (setBeforeClear ? bt1 : 0));

            EvmuCpu_setPc(pCpu, 0);
            GBL_CTX_VERIFY_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pCpu), 1));
            GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, EVMU_ADDRESS_SFR_BTCR),
                             run | (count == 31 ? bt1 : 0));
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(baseTimerWritesPreserveConcurrentFlags) {
    const EvmuWord bt0 = EVMU_SFR_BTCR_INT0_SRC_MASK;
    const EvmuWord bt1 = EVMU_SFR_BTCR_INT1_SRC_MASK;
    const struct {
        EvmuWord program[3];
        unsigned cycles;
        unsigned period;
        EvmuWord control;
        EvmuWord edgeFlags;
        EvmuWord flagsAfterLateWrite;
    } cases[] = {
        { { EVMU_OPCODE_MOV | 1,       0x7f, 0x54 }, 2,   128, 0x54, bt1,       0 },
        { { EVMU_OPCODE_ST | 1,        0x7f, 0    }, 1,   128, 0x54, bt1,       0 },
        { { EVMU_OPCODE_MOV_IND | 2,   0x54, 0    }, 1,   128, 0x54, bt1,       0 },
        { { EVMU_OPCODE_MOV | 1,       0x7f, 0x75 }, 2, 16384, 0x75, bt0 | bt1, 0 },
        { { EVMU_OPCODE_CLR1 | 0x11,   0x7f, 0    }, 1, 16384, 0x75, bt0 | bt1, bt1 },
    };
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuCpu* pCpu = pDevice->pCpu;
    EvmuRam* pRam = pFixture->pRam;
    const EvmuAddress btcr = EVMU_ADDRESS_SFR_BTCR;

    EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, 0);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_ISL, 0xd0);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_PSW, 0);
    EvmuRam_writeData(pRam, 2, 0x7f); // R2 addresses BTCR through @R2.

    for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
        size_t length = sizeof(cases[i].program);
        GBL_TEST_CALL(EvmuFlash_writeBytes(pDevice->pFlash, 0, cases[i].program, &length));
        for(unsigned cut = 0; cut < 3; ++cut) {
            // End the write a cycle before, on, or a cycle after the edge.
            stepTimers_(pDevice, 0);
            EvmuRam_writeData(pRam, btcr, 0);
            EvmuRam_writeData(pRam, btcr, cases[i].control);
            stepTimers_(pDevice, cases[i].period - 2);
            // Discard the earlier BT1 flags in the shared-wrap cases.
            EvmuRam_writeData(pRam, btcr, cases[i].control);
            stepTimers_(pDevice, 2 + cut - cases[i].cycles);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_ACC, cases[i].control);
            EvmuCpu_setPc(pCpu, 0);

            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pCpu), 1));
            const EvmuWord flags = cut == 0 ? 0 :
                                   cut == 1 ? cases[i].edgeFlags : cases[i].flagsAfterLateWrite;
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, btcr), cases[i].control | flags);
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timerBitBranchesSampleBeforeFinalCycle) {
    const struct {
        EvmuAddress control;
        EvmuAddress lowReload;
        EvmuAddress observed;
        EvmuWord run;
        EvmuWord lowSeed;
        EvmuWord highSeed;
        unsigned bit;
        GblBool bitWasSet;
    } timers[] = {
        { EVMU_ADDRESS_SFR_T0CNT, EVMU_ADDRESS_SFR_T0LR, EVMU_ADDRESS_SFR_T0CNT,
          0x40, 0xfe, 0,    1, GBL_FALSE },
        { EVMU_ADDRESS_SFR_T1CNT, EVMU_ADDRESS_SFR_T1LR, EVMU_ADDRESS_SFR_T1L,
          0x40, 0x7e, 0,    7, GBL_FALSE },
        // The hardware cuts cover a rising T0L bit, a falling T1H bit
        // on split-mode reload, and a rising T1H bit on long-mode carry.
        { EVMU_ADDRESS_SFR_T0CNT, EVMU_ADDRESS_SFR_T0LR, EVMU_ADDRESS_SFR_T0L,
          0x40, 0x7e, 0,    7, GBL_FALSE },
        { EVMU_ADDRESS_SFR_T1CNT, EVMU_ADDRESS_SFR_T1LR, EVMU_ADDRESS_SFR_T1H,
          0x80, 0,    0xfe, 7, GBL_TRUE },
        { EVMU_ADDRESS_SFR_T1CNT, EVMU_ADDRESS_SFR_T1LR, EVMU_ADDRESS_SFR_T1H,
          0xe0, 0xfe, 0x52, 0, GBL_FALSE },
        // The overflow polling controls use T1CNT rather than the count.
        { EVMU_ADDRESS_SFR_T1CNT, EVMU_ADDRESS_SFR_T1LR, EVMU_ADDRESS_SFR_T1CNT,
          0x80, 0,    0xfe, 3, GBL_FALSE },
    };
    const struct {
        EvmuWord opcode;
        unsigned nextWhenClear;
        unsigned nextWhenSet;
    } branches[] = {
        { EVMU_OPCODE_BP, 3, 4 },
        { EVMU_OPCODE_BN, 4, 3 },
    };
    EvmuCpu* pCpu = pFixture->pDevice->pCpu;

    EvmuRam_setProgramSrc(pFixture->pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0);
    EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_IE, 0);
    for(size_t timer = 0; timer < GBL_COUNT_OF(timers); ++timer) {
        const EvmuAddress observed = timers[timer].observed;
        const EvmuWord mask = 1u << timers[timer].bit;

        for(size_t branch = 0; branch < GBL_COUNT_OF(branches); ++branch) {
            const EvmuWord bytes[] = {
                branches[branch].opcode | 0x10 | timers[timer].bit,
                observed & 0xff,
                1,
            };
            size_t length = sizeof(bytes);
            GBL_CTX_VERIFY_CALL(EvmuFlash_writeBytes(pFixture->pDevice->pFlash, 0, bytes, &length));

            for(unsigned changesOnFirstCycle = 0; changesOnFirstCycle < 2; ++changesOnFirstCycle) {
                EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0CNT, 0);
                EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1CNT, 0);
                EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T0PRR, 0xff);
                EvmuRam_writeData(pFixture->pRam, timers[timer].lowReload, timers[timer].lowSeed);
                EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1HR, timers[timer].highSeed);
                EvmuRam_writeData(pFixture->pRam, timers[timer].control, timers[timer].run);
                EvmuRam_writeData(pFixture->pRam, EVMU_ADDRESS_SFR_T1HR, 0);
                stepTimers_(pFixture->pDevice, 1 + changesOnFirstCycle);

                const GblBool bitWasSet = timers[timer].bitWasSet;
                GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, observed) & mask, bitWasSet ? mask : 0);

                EvmuCpu_setPc(pCpu, 0);
                GBL_CTX_VERIFY_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pCpu), 1));
                GBL_TEST_COMPARE(EvmuRam_readData(pFixture->pRam, observed) & mask, bitWasSet ? 0 : mask);
                const GblBool sampledBit = changesOnFirstCycle ? !bitWasSet : bitWasSet;
                GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), sampledBit ?
                                 branches[branch].nextWhenSet : branches[branch].nextWhenClear);
            }
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_REGISTER(timer0LongModeRunGates,
                  timer0PrescalerRunsWhileStopped,
                  timerBitBranchesSampleBeforeFinalCycle,
                  baseTimerSharesTimer0Prescaler,
                  baseTimerReadSamplesAtInstructionStart,
                  timer0QuietExternalClock,
                  baseTimerLivePeriodWriteDetectsFallingTap,
                  baseTimerEdgeSurvivesConcurrentFlagClear,
                  baseTimerWritesPreserveConcurrentFlags,
                  timer1LongModeClockRates,
                  timer1LongModeRunningReload,
                  timer1LongModeLowRunGate);
