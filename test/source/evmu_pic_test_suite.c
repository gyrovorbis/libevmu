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
    // Poll again if the first update consumes the post-RETI acceptance delay.
    return EvmuPic_update(pPic) || EvmuPic_update(pPic);
}

static const struct {
    EvmuWord enable;
    EvmuWord flag;
    unsigned flagBit;
} baseSources_[] = {
    { EVMU_SFR_BTCR_INT0_REQ_EN_MASK, EVMU_SFR_BTCR_INT0_SRC_MASK, EVMU_SFR_BTCR_INT0_SRC_POS },
    { EVMU_SFR_BTCR_INT1_REQ_EN_MASK, EVMU_SFR_BTCR_INT1_SRC_MASK, EVMU_SFR_BTCR_INT1_SRC_POS },
};

static EvmuWord latchBaseFlags_(EvmuDevice* pDevice, EvmuWord enables, EvmuWord flags) {
    EvmuRam* pRam = pDevice->pRam;
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_ISL, 0xd0); // CPU cycles
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_BTCR, EVMU_SFR_BTCR_OP_CTRL_MASK | enables);
    for(unsigned cycle = 0; cycle <= 16384; ++cycle) {
        EvmuTimers_update(pDevice->pTimers);
        const EvmuWord btcr = EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_BTCR);
        if((btcr & flags) == flags) {
            const EvmuWord stopped = btcr & ~EVMU_SFR_BTCR_OP_CTRL_MASK;
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_BTCR, stopped);
            return stopped;
        }
    }
    return 0;
}

GBL_TEST_CASE(baseTimerLateLocalEnable) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuPic* pPic = pDevice->pPic;

    for(unsigned source = 0; source < GBL_COUNT_OF(baseSources_); ++source) {
        const EvmuWord enable = baseSources_[source].enable;
        const EvmuWord flag = baseSources_[source].flag;
        for(unsigned initialEnable = 0; initialEnable < 2; ++initialEnable) {
            for(unsigned clear = 0; clear < 2; ++clear) {
                resetInterruptProbe_(pDevice);
                const EvmuWord latched =
                    latchBaseFlags_(pDevice, initialEnable ? enable : 0, flag);
                GBL_TEST_VERIFY(latched & flag);
                GBL_TEST_VERIFY(!EvmuPic_update(pPic));

                const EvmuWord staged = latched & ~(enable | (clear ? flag : 0));
                EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_BTCR, staged);
                EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
                GBL_TEST_VERIFY(!EvmuPic_update(pPic));
                EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_BTCR, staged | enable);
                GBL_TEST_COMPARE(EvmuPic_update(pPic), !clear);
                GBL_TEST_COMPARE(EvmuCpu_pc(pDevice->pCpu),
                                 clear ? 0x0200 : EVMU_ISR_ADDR_EXT_INT3_TBASE);
            }
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(baseTimerSoftwareFlagWrites) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuPic* pPic = pDevice->pPic;

    for(unsigned source = 0; source < GBL_COUNT_OF(baseSources_); ++source) {
        const EvmuWord enable = baseSources_[source].enable;
        const EvmuWord flag = baseSources_[source].flag;
        for(unsigned store = 0; store < 2; ++store) {
            for(unsigned ramControl = 0; ramControl < 2; ++ramControl) {
                resetInterruptProbe_(pDevice);
                EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_BTCR, enable);
                EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_ACC, enable | flag);
                const EvmuDecodedInstruction instruction = {
                    .opcode = store ? EVMU_OPCODE_ST : EVMU_OPCODE_SET1,
                    .operands = {
                        .direct = ramControl ? 0x20 : EVMU_ADDRESS_SFR_BTCR,
                        .bit = baseSources_[source].flagBit,
                    },
                };
                GBL_TEST_CALL(EvmuCpu_execute(pDevice->pCpu, &instruction));
                GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_BTCR),
                                 ramControl ? enable : enable | flag);
                GBL_TEST_VERIFY(!EvmuPic_update(pPic));
                EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
                GBL_TEST_COMPARE(EvmuPic_update(pPic), !ramControl);
            }
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(baseTimerSharedVectorReentry) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuPic* pPic = pDevice->pPic;
    EvmuCpu* pCpu = pDevice->pCpu;
    const EvmuDecodedInstruction reti = { .opcode = EVMU_OPCODE_RETI };
    const EvmuWord enables = baseSources_[0].enable | baseSources_[1].enable;
    const EvmuWord flags = baseSources_[0].flag | baseSources_[1].flag;

    for(unsigned first = 0; first < GBL_COUNT_OF(baseSources_); ++first) {
        resetInterruptProbe_(pDevice);
        const EvmuWord latched = latchBaseFlags_(pDevice, enables, flags);
        GBL_TEST_COMPARE(latched, enables | flags);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
        GBL_TEST_VERIFY(pollInterrupt_(pPic));
        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), EVMU_ISR_ADDR_EXT_INT3_TBASE);

        const EvmuWord other = latched & ~baseSources_[first].flag;
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_BTCR, other);
        GBL_TEST_CALL(EvmuCpu_execute(pCpu, &reti));
        GBL_TEST_VERIFY(pollInterrupt_(pPic));
        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), EVMU_ISR_ADDR_EXT_INT3_TBASE);

        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_BTCR, enables);
        GBL_TEST_CALL(EvmuCpu_execute(pCpu, &reti));
        GBL_TEST_VERIFY(!pollInterrupt_(pPic));
        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), 0x0200);
    }

    // A separate external source can still request this vector.
    EvmuPic_raiseIrq(pPic, EVMU_IRQ_EXT_INT3_TBASE);
    GBL_TEST_VERIFY(pollInterrupt_(pPic));
    GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), EVMU_ISR_ADDR_EXT_INT3_TBASE);

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(pconWritesDeferInterruptAcceptance) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuCpu* pCpu = pDevice->pCpu;
    const EvmuAddress start = 0x0200;
    const struct {
        EvmuWord opcode;
        EvmuWord sfrAddressBit;
        GblBool write;
    } forms[] = {
        { EVMU_OPCODE_CLR1, 0x10, GBL_TRUE },
        { EVMU_OPCODE_ST,   0x01, GBL_TRUE },
        { EVMU_OPCODE_MOV,  0x01, GBL_TRUE },
        { EVMU_OPCODE_LD,   0x01, GBL_FALSE },
    };

    for(unsigned i = 0; i < GBL_COUNT_OF(forms); ++i) {
        for(unsigned pcon = 0; pcon < 2; ++pcon) {
            resetInterruptProbe_(pDevice);
            GBL_TEST_CALL(EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0));
            const EvmuWord opcode = forms[i].opcode | (pcon ? forms[i].sfrAddressBit : 0);
            const EvmuAddress nextPc = start + EvmuIsa_format(opcode)->bytes;
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, start, opcode));
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, start + 1,
                pcon ? (EvmuWord)EVMU_ADDRESS_SFR_PCON : 0x20));
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, start + 2, 0)); // MOV immediate or NOP
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, nextPc, EVMU_OPCODE_NOP));
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_ACC, 0);
            EvmuRam_writeData(pRam, 0x20, 0);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, 0x03);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);

            const GblBool defer = pcon && forms[i].write;
            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
            if(defer) {
                GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), nextPc);
                GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x7f);
                GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
            }
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), EVMU_ISR_ADDR_T1);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x81);
            const EvmuAddress savedPc = EvmuRam_viewStack(pRam, 1) |
                                        (EvmuRam_viewStack(pRam, 0) << 8);
            GBL_TEST_COMPARE(savedPc, nextPc + defer);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_PCON), 0xfc);
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(nestedInterruptWaitsForBothPconWrites) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuCpu* pCpu = pDevice->pCpu;
    const EvmuAddress lowVector = EVMU_ISR_ADDR_T1;
    const EvmuWord handler[] = {
        EVMU_OPCODE_CLR1 | 0x10, (EvmuWord)EVMU_ADDRESS_SFR_PCON,
        EVMU_OPCODE_CLR1 | 0x10, (EvmuWord)EVMU_ADDRESS_SFR_PCON,
        EVMU_OPCODE_NOP,
    };

    resetInterruptProbe_(pDevice);
    GBL_TEST_CALL(EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0));
    GBL_TEST_CALL(EvmuRam_writeProgram(pRam, 0x0200, EVMU_OPCODE_NOP));
    for(unsigned byte = 0; byte < sizeof(handler); ++byte)
        GBL_TEST_CALL(EvmuRam_writeProgram(pRam, lowVector + byte, handler[byte]));
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, 0x03);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IP, EVMU_SFR_IP_T0H_MASK);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
    GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), lowVector);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, 0);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0CNT, 0x0c);

    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
    GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), lowVector + 2);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
    GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), lowVector + 4);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
    GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), EVMU_ISR_ADDR_T0H);
    GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x83);
    const EvmuAddress savedPc = EvmuRam_viewStack(pRam, 1) |
                                (EvmuRam_viewStack(pRam, 0) << 8);
    GBL_TEST_COMPARE(savedPc, lowVector + sizeof(handler));

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(highPriorityOverflowDuringEntry) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuCpu* pCpu = pDevice->pCpu;
    const EvmuAddress start = 0x0200;
    const EvmuAddress marker = 0x20;
    const struct {
        EvmuAddress vector, control, reload;
        EvmuWord priority, running, pending;
    } timer[] = {
        { EVMU_ISR_ADDR_T0H, EVMU_ADDRESS_SFR_T0CNT, EVMU_ADDRESS_SFR_T0HR,
          EVMU_SFR_IP_T0H_MASK, 0x84, 0x0c },
        { EVMU_ISR_ADDR_T1, EVMU_ADDRESS_SFR_T1CNT, EVMU_ADDRESS_SFR_T1LR,
          EVMU_SFR_IP_T1_MASK, 0x41, 0x03 },
    };

    for(unsigned high = 0; high < GBL_COUNT_OF(timer); ++high) {
        const unsigned low = high ^ 1;
        // Place the high overflow in either of the two entry cycles.
        for(unsigned late = 0; late < 2; ++late) {
            const EvmuWord program[] = {
                EVMU_OPCODE_MOV | 1, (EvmuWord)timer[high].control, timer[high].running,
                EVMU_OPCODE_NOP,
            };
            resetInterruptProbe_(pDevice);
            GBL_TEST_CALL(EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0));
            for(unsigned byte = 0; byte < sizeof(program); ++byte)
                GBL_TEST_CALL(EvmuRam_writeProgram(pRam, start + byte, program[byte]));
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, timer[low].vector, EVMU_OPCODE_INC));
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, timer[low].vector + 1, marker));
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_PSW, 0);
            EvmuRam_writeData(pRam, marker, 0);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0PRR, 0xff);
            EvmuRam_writeData(pRam, timer[high].reload, 0xfe - late);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IP, timer[high].priority);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);

            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1)); // timer start
            EvmuRam_writeData(pRam, timer[low].control, timer[low].pending);
            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1)); // foreground NOP
            if(late) {
                GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), timer[low].vector);
                GBL_TEST_COMPARE(EvmuRam_readData(pRam, marker), 0);
                GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1)); // vector INC
            }
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), timer[high].vector);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x83);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, marker), late);
            const EvmuAddress innerPc = EvmuRam_viewStack(pRam, 1) |
                                        (EvmuRam_viewStack(pRam, 0) << 8);
            const EvmuAddress outerPc = EvmuRam_viewStack(pRam, 3) |
                                        (EvmuRam_viewStack(pRam, 2) << 8);
            GBL_TEST_COMPARE(innerPc, timer[low].vector + 2 * late);
            GBL_TEST_COMPARE(outerPc, start + sizeof(program));
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timer0LowInterruptFollowsItsFlag) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuPic* pPic = pDevice->pPic;
    EvmuCpu* pCpu = pDevice->pCpu;
    const EvmuDecodedInstruction reti = { .opcode = EVMU_OPCODE_RETI };
    const EvmuWord running = EVMU_SFR_T0CNT_P0LRUN_MASK;
    const EvmuWord enable = EVMU_SFR_T0CNT_T0LIE_MASK;
    const EvmuWord flag = EVMU_SFR_T0CNT_T0LOVF_MASK;
    const EvmuAddress control = EVMU_ADDRESS_SFR_T0CNT;

    for(unsigned overflowInHandler = 0; overflowInHandler < 2; ++overflowInHandler) {
        resetInterruptProbe_(pDevice);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0PRR, 0xff);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0LR, 0xfc);
        EvmuRam_writeData(pRam, control, running | (overflowInHandler ? enable : 0));
        GBL_TEST_VERIFY(waitForFlags_(pDevice, control, flag));

        // A latched flag can outlive the stopped timer with its gate closed.
        if(!overflowInHandler)
            EvmuRam_writeData(pRam, control, flag);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
        if(!overflowInHandler) {
            GBL_TEST_VERIFY(!pollInterrupt_(pPic));
            EvmuRam_writeData(pRam, control, flag | enable);
        }
        GBL_TEST_VERIFY(pollInterrupt_(pPic));
        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), EVMU_ISR_ADDR_EXT_INT2_T0L);

        if(overflowInHandler) {
            // A second overflow while this handler is active sets the
            // same flag. One acknowledgment clears the pending request.
            EvmuRam_writeData(pRam, control, running | enable);
            GBL_TEST_VERIFY(waitForFlags_(pDevice, control, flag));
        }
        EvmuRam_writeData(pRam, control, enable);
        GBL_TEST_CALL(EvmuCpu_execute(pCpu, &reti));
        GBL_TEST_VERIFY(!pollInterrupt_(pPic));
        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), 0x0200);
    }

    EvmuPic_raiseIrq(pPic, EVMU_IRQ_EXT_INT2_T0L);
    GBL_TEST_VERIFY(pollInterrupt_(pPic));
    GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), EVMU_ISR_ADDR_EXT_INT2_T0L);

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timer0LowInterruptAcrossModeChanges) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuPic* pPic = pDevice->pPic;
    EvmuCpu* pCpu = pDevice->pCpu;
    const EvmuAddress control = EVMU_ADDRESS_SFR_T0CNT;
    const EvmuWord longMode = EVMU_SFR_T0CNT_P0LONG_MASK;
    const EvmuWord runLow = EVMU_SFR_T0CNT_P0LRUN_MASK;
    const EvmuWord enable = EVMU_SFR_T0CNT_T0LIE_MASK;
    const EvmuWord flag = EVMU_SFR_T0CNT_T0LOVF_MASK;
    const EvmuWord master = EVMU_SFR_IE_IE7_MASK;

    // Start with a natural split-mode flag or a software assertion in
    // long mode. Hold the request behind either gate through the transition.
    for(unsigned natural = 0; natural < 2; ++natural) {
        for(unsigned masterLast = 0; masterLast < 2; ++masterLast) {
            for(unsigned clear = 0; clear < 2; ++clear) {
                resetInterruptProbe_(pDevice);
                const EvmuWord initialEnable = masterLast ? enable : 0;
                EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, masterLast ? 0 : master);
                if(natural) {
                    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0PRR, 0xff);
                    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0LR, 0xfc);
                    EvmuRam_writeData(pRam, control, runLow | initialEnable);
                    GBL_TEST_VERIFY(waitForFlags_(pDevice, control, flag));
                }
                EvmuRam_writeData(pRam, control, longMode | flag | initialEnable);
                GBL_TEST_VERIFY(!pollInterrupt_(pPic));
                const EvmuWord stopped = longMode | (clear ? 0 : flag);
                EvmuRam_writeData(pRam, control, stopped | initialEnable);
                EvmuRam_writeData(pRam, control, stopped | enable);
                EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, master);
                GBL_TEST_COMPARE(pollInterrupt_(pPic), !clear);
                GBL_TEST_COMPARE(EvmuCpu_pc(pCpu),
                                 clear ? 0x0200 : EVMU_ISR_ADDR_EXT_INT2_T0L);
            }
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(timer0LongModeCarryAndWrapInterrupts) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuCpu* pCpu = pDevice->pCpu;
    const EvmuAddress start = 0x0200;
    const EvmuAddress control = EVMU_ADDRESS_SFR_T0CNT;
    const EvmuWord lowFlag = EVMU_SFR_T0CNT_T0LOVF_MASK;
    const EvmuWord highFlag = EVMU_SFR_T0CNT_P0HOVF_MASK;
    const EvmuWord bothFlags = lowFlag | highFlag;
    const EvmuWord stopped = EVMU_SFR_T0CNT_P0LONG_MASK |
                             EVMU_SFR_T0CNT_T0LIE_MASK | EVMU_SFR_T0CNT_T0HIE_MASK;
    const EvmuWord running = stopped | EVMU_SFR_T0CNT_P0LRUN_MASK |
                                       EVMU_SFR_T0CNT_P0HRUN_MASK;

    for(unsigned fullWrap = 0; fullWrap < 2; ++fullWrap) {
        resetInterruptProbe_(pDevice);
        EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0);
        GBL_TEST_CALL(EvmuRam_writeProgram(pRam, EVMU_ISR_ADDR_EXT_INT2_T0L, EVMU_OPCODE_RETI));
        for(unsigned i = 0; i < 7; ++i)
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, start + i, EVMU_OPCODE_NOP));

        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0PRR, 0xff);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0LR, 0xfc);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0HR, fullWrap ? 0xff : 0x52);
        EvmuRam_writeData(pRam, control, running);
        for(unsigned i = 0; i < 5; ++i)
            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));

        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), start + 5);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0H), fullWrap ? 0xff : 0x53);
        const EvmuWord flags = EvmuRam_readData(pRam, control) & bothFlags;
        GBL_TEST_COMPARE(flags, fullWrap ? bothFlags : 0);
        EvmuRam_writeData(pRam, control, stopped | flags);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
        GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
        if(fullWrap) {
            // Equal-priority interrupts use the low vector first, then
            // the high vector after acknowledgment and a foreground NOP.
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), EVMU_ISR_ADDR_EXT_INT2_T0L);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x81);
            GBL_TEST_COMPARE(EvmuRam_viewStack(pRam, 1), (start + 6) & 0xff);
            EvmuRam_writeData(pRam, control, stopped | highFlag);
            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), start + 6);
            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), EVMU_ISR_ADDR_T0H);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x81);
            GBL_TEST_COMPARE(EvmuRam_viewStack(pRam, 1), (start + 7) & 0xff);
        } else {
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), start + 6);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x7f);
        }
    }

    GBL_TEST_CASE_END;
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
    // Overflow the 16-bit counter while the master or local gate is closed.
    // Vary whether the flag is cleared before unmasking.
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
    // Set both flags with IE7 clear, varying which timer overflows first.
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

    // Stop both counters with their flags set. Acknowledging either
    // source leaves the other pending on the shared vector.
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

GBL_TEST_CASE(timer0InterruptEntryMatchesHardware) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuRam* pRam = pDevice->pRam;
    EvmuCpu* pCpu = pDevice->pCpu;
    const EvmuAddress setup = 0x0200;
    const EvmuAddress tail = 0x0300;
    const EvmuAddress foreground = 0x0400;
    const EvmuAddress vector = EVMU_ISR_ADDR_T0H;

    // Vary T0H overflow timing around flag clears and RETI. Check the
    // saved PC, stack depth, and live T0L at the vector.
    enum { RAM_CLEAR, HIGH_CLEAR, LOW_CLEAR, RETURN, BRANCH_THEN_RETURN };
    const struct {
        unsigned arm, nops;
        EvmuAddress savedPc;
        EvmuWord sp, vectorCount, control;
    } cases[] = {
        { RAM_CLEAR,          56, 0x0320, 0x83, 0x04, 0xee },
        { HIGH_CLEAR,         56, 0x0320, 0x83, 0x04, 0xee },
        { LOW_CLEAR,          56, 0x0320, 0x83, 0x04, 0xee },
        { RAM_CLEAR,          57, 0x0320, 0x83, 0x05, 0xee },
        { HIGH_CLEAR,         57, 0,      0,    0,    0    },
        { LOW_CLEAR,          57, 0x0320, 0x83, 0x05, 0xec },
        { HIGH_CLEAR,         58, 0x0302, 0x83, 0x04, 0xe6 },
        { RETURN,             55, 0x0400, 0x83, 0x04, 0xee },
        { RETURN,             57, 0x0400, 0x83, 0x06, 0xee },
        { BRANCH_THEN_RETURN, 57, 0x0302, 0x85, 0x04, 0xee },
        { RETURN,             58, 0x0400, 0x83, 0x07, 0xee },
        { BRANCH_THEN_RETURN, 58, 0x0302, 0x85, 0x05, 0xee },
    };

    for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
        const unsigned arm = cases[i].arm;
        const GblBool inHandler = arm >= RETURN;
        const EvmuAddress sled = tail - cases[i].nops;
        const EvmuWord setupCode[] = {
            EVMU_OPCODE_MOV | 1, (EvmuWord)EVMU_ADDRESS_SFR_T0CNT, 0xe4,
            EVMU_OPCODE_MOV | 1, (EvmuWord)EVMU_ADDRESS_SFR_T0LR, 0,
            EVMU_OPCODE_MOV | 1, (EvmuWord)EVMU_ADDRESS_SFR_T0HR, 0,
            inHandler? EVMU_OPCODE_JMPF : EVMU_OPCODE_CALLF, sled >> 8, (EvmuWord)sled,
        };
        const EvmuWord t1Code[] = {
            EVMU_OPCODE_MOV | 1, (EvmuWord)EVMU_ADDRESS_SFR_T1CNT, 0,
            EVMU_OPCODE_JMPF, setup >> 8, (EvmuWord)setup,
        };
        const EvmuWord phaseCode[] = {
            arm == RETURN ? EVMU_OPCODE_RETI :
            arm == BRANCH_THEN_RETURN ? EVMU_OPCODE_BR :
            arm == RAM_CLEAR ? EVMU_OPCODE_CLR1 | 1 :
            EVMU_OPCODE_CLR1 | 0x10 | (arm == HIGH_CLEAR ? 3 : 1),
            arm == RAM_CLEAR ? 0x30 :
            inHandler ? 0 : (EvmuWord)EVMU_ADDRESS_SFR_T0CNT,
            inHandler ? EVMU_OPCODE_RETI : EVMU_OPCODE_BR,
            0x1c, // Branch from 0x0302 to 0x0320 in the clear cases.
        };

        resetInterruptProbe_(pDevice);
        GBL_TEST_CALL(EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0));
        for(EvmuAddress pc = tail - 64; pc < tail; ++pc)
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, pc, EVMU_OPCODE_NOP));
        for(size_t j = 0; j < sizeof(setupCode); ++j)
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, setup + j, setupCode[j]));
        for(size_t j = 0; j < sizeof(phaseCode); ++j)
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, tail + j, phaseCode[j]));
        for(size_t j = 0; j < sizeof(t1Code); ++j)
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, EVMU_ISR_ADDR_T1 + j, t1Code[j]));
        GBL_TEST_CALL(EvmuRam_writeProgram(pRam, foreground, EVMU_OPCODE_BR));
        GBL_TEST_CALL(EvmuRam_writeProgram(pRam, foreground + 1, 0xfe));
        GBL_TEST_CALL(EvmuRam_writeProgram(pRam, 0x0320, EVMU_OPCODE_BR));
        GBL_TEST_CALL(EvmuRam_writeProgram(pRam, 0x0321, 0xfe));
        GBL_TEST_CALL(EvmuRam_writeProgram(pRam, vector, EVMU_OPCODE_LD | 1));
        GBL_TEST_CALL(EvmuRam_writeProgram(pRam, vector + 1, (EvmuWord)EVMU_ADDRESS_SFR_T0L));

        EvmuCpu_setPc(pCpu, inHandler? foreground : setup);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_SP, inHandler? 0x81 : 0x7f);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0PRR, 0xff);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0LR, 0xc0);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0HR, 0xff);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IP, EVMU_SFR_IP_T0H_MASK);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, inHandler? 0x03 : 0);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_PSW, 0);
        EvmuRam_writeData(pRam, 0x30, 2);

        for(unsigned step = 0; step < 128 && EvmuCpu_pc(pCpu) != vector; ++step)
            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));

        if(!cases[i].savedPc) {
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), 0x0320);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0CNT), 0xe6);
            continue;
        }

        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), vector);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), cases[i].sp);
        const EvmuAddress savedPc = EvmuRam_readData(pRam, cases[i].sp - 1) |
                                    (EvmuRam_readData(pRam, cases[i].sp) << 8);
        GBL_TEST_COMPARE(savedPc, cases[i].savedPc);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T0CNT), cases[i].control);
        GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_ACC), cases[i].vectorCount);
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(lowerPriorityTimerResumesAfterReti) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuCpu* pCpu = pDevice->pCpu;
    EvmuRam* pRam = pDevice->pRam;
    enum {
        LAUNCH = 0x0200,
        HALT_ONE_CYCLE_RESUME = 0x0210,
        HALT_TWO_CYCLE_RESUME = 0x0220,
        HIGH_HANDLER = 0x0300,
        BEFORE_RETURN = 0x0400,
        MARKER = 0x32,
        CONTROL_BEFORE_RETURN = 0x33
    };
    const struct {
        EvmuAddress vector, control, lowReload, highReload;
        EvmuWord run, priority, overflow;
    } timers[] = {
        { EVMU_ISR_ADDR_T0H, EVMU_ADDRESS_SFR_T0CNT,
          EVMU_ADDRESS_SFR_T0LR, EVMU_ADDRESS_SFR_T0HR,
          0xe4, EVMU_SFR_IP_T0H_MASK, EVMU_SFR_T0CNT_P0HOVF_MASK },
        { EVMU_ISR_ADDR_T1, EVMU_ADDRESS_SFR_T1CNT,
          EVMU_ADDRESS_SFR_T1LR, EVMU_ADDRESS_SFR_T1HR,
          0x41, EVMU_SFR_IP_T1_MASK, EVMU_SFR_T1CNT_T1LOVF_MASK },
    };
    // Vary the delay so the low overflow can occur on either side of the
    // high handler's final flag read.
    const struct {
        unsigned nops;
        GblBool pendingBeforeReturn;
        EvmuWord markerAtEntry;
    } cases[] = {
        { 52, GBL_FALSE, 2 },
        { 54, GBL_FALSE, 1 },
        { 56, GBL_FALSE, 1 },
        { 58, GBL_TRUE,  1 },
        { 60, GBL_TRUE,  1 },
        { 68, GBL_TRUE,  1 },
    };

    for(unsigned mode = 0; mode < 4; ++mode) {
        const unsigned high = mode & 1u;
        const unsigned low = high ^ 1u;
        const GblBool twoCycleResume = (mode & 2u) != 0;
        const EvmuAddress halt = twoCycleResume ? HALT_TWO_CYCLE_RESUME : HALT_ONE_CYCLE_RESUME;
        const EvmuAddress resume = halt + 2;
        const EvmuAddress secondInstruction = resume + (twoCycleResume ? 3 : 2);

        for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
            const EvmuAddress sled = BEFORE_RETURN - cases[i].nops;
            const EvmuWord program[] = {
                [EVMU_ISR_ADDR_T0H] = EVMU_OPCODE_JMPF, HIGH_HANDLER >> 8, HIGH_HANDLER & 0xff,
                [EVMU_ISR_ADDR_T1] = EVMU_OPCODE_JMPF, HIGH_HANDLER >> 8, HIGH_HANDLER & 0xff,
                [LAUNCH] = EVMU_OPCODE_MOV | 1, (EvmuWord)timers[high].control, timers[high].run,
                EVMU_OPCODE_JMPF, halt >> 8, (EvmuWord)halt,
                [HALT_ONE_CYCLE_RESUME] = EVMU_OPCODE_SET1 | 0x10, (EvmuWord)EVMU_ADDRESS_SFR_PCON,
                EVMU_OPCODE_INC, MARKER, EVMU_OPCODE_MOV, MARKER, 2, EVMU_OPCODE_BR, 0xfe,
                [HALT_TWO_CYCLE_RESUME] = EVMU_OPCODE_SET1 | 0x10, (EvmuWord)EVMU_ADDRESS_SFR_PCON,
                EVMU_OPCODE_MOV, MARKER, 1, EVMU_OPCODE_MOV, MARKER, 2, EVMU_OPCODE_BR, 0xfe,
                [HIGH_HANDLER] = EVMU_OPCODE_MOV | 1, (EvmuWord)timers[high].control, 0,
                EVMU_OPCODE_MOV | 1, (EvmuWord)timers[low].control, timers[low].run,
                EVMU_OPCODE_MOV | 1, (EvmuWord)timers[low].lowReload, 0,
                EVMU_OPCODE_MOV | 1, (EvmuWord)timers[low].highReload, 0,
                EVMU_OPCODE_JMPF, sled >> 8, (EvmuWord)sled,
                // The space before BEFORE_RETURN is filled with NOPs.
                [BEFORE_RETURN] = EVMU_OPCODE_LD | 1, (EvmuWord)timers[low].control,
                EVMU_OPCODE_ST, CONTROL_BEFORE_RETURN, EVMU_OPCODE_RETI
            };

            resetInterruptProbe_(pDevice);
            GBL_TEST_CALL(EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0));
            for(EvmuAddress pc = 0; pc < sizeof(program); ++pc)
                GBL_TEST_CALL(EvmuRam_writeProgram(pRam, pc, program[pc]));
            EvmuCpu_setPc(pCpu, LAUNCH);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_SP, 0x81);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_PSW, 0);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IP, timers[high].priority);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0PRR, 0xff);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0LR, 0xc0);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T0HR, 0xff);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1LR, 0xc0);

            const EvmuAddress expectedLowPc =
                cases[i].markerAtEntry == 1 ? secondInstruction : secondInstruction + 3;
            const EvmuAddress vectors[] = { timers[high].vector, timers[low].vector };
            const EvmuAddress returnPcs[] = { resume, expectedLowPc };
            for(size_t entry = 0; entry < GBL_COUNT_OF(vectors); ++entry) {
                for(unsigned step = 0; step < 128 && EvmuCpu_pc(pCpu) != vectors[entry]; ++step)
                    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
                GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), vectors[entry]);
                GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x83);
                const EvmuAddress savedPc = EvmuRam_readData(pRam, 0x82) |
                                            (EvmuRam_readData(pRam, 0x83) << 8);
                GBL_TEST_COMPARE(savedPc, returnPcs[entry]);
            }
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, MARKER), cases[i].markerAtEntry);
            const GblBool pending =
                (EvmuRam_readData(pRam, CONTROL_BEFORE_RETURN) & timers[low].overflow) != 0;
            GBL_TEST_COMPARE(pending, cases[i].pendingBeforeReturn);
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(pendingTimersUsePriorityAfterReti) {
    EvmuDevice* pDevice = pFixture->pDevice;
    EvmuCpu* pCpu = pDevice->pCpu;
    EvmuRam* pRam = pDevice->pRam;
    enum { MARKER = 0x32 };
    const EvmuWord foreground[] = {
        EVMU_OPCODE_INC, MARKER,
        EVMU_OPCODE_INC, MARKER,
        EVMU_OPCODE_INC, MARKER,
        EVMU_OPCODE_INC, MARKER,
    };
    // Use stopped timers so the flag state at RETI determines which
    // requests can be serviced after the foreground resumes.
    const struct {
        EvmuAddress vector, control, outerPc;
        EvmuWord priority, stopped, flag, outerMarker;
    } timers[] = {
        { EVMU_ISR_ADDR_T0H, EVMU_ADDRESS_SFR_T0CNT, 0x08a0,
          EVMU_SFR_IP_T0H_MASK, 0x26, EVMU_SFR_T0CNT_P0HOVF_MASK, 0x40 },
        { EVMU_ISR_ADDR_T1, EVMU_ADDRESS_SFR_T1CNT, 0x089c,
          EVMU_SFR_IP_T1_MASK, 0x01, EVMU_SFR_T1CNT_T1LOVF_MASK, 0x3e },
    };

    for(unsigned high = 0; high < GBL_COUNT_OF(timers); ++high) {
        const EvmuAddress start = timers[high].outerPc - 2;
        for(unsigned pending = 0; pending < 4; ++pending) {
            resetInterruptProbe_(pDevice);
            GBL_TEST_CALL(EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0));
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, EVMU_ISR_ADDR_T0H, EVMU_OPCODE_RETI));
            GBL_TEST_CALL(EvmuRam_writeProgram(pRam, EVMU_ISR_ADDR_T1, EVMU_OPCODE_RETI));
            for(size_t i = 0; i < GBL_COUNT_OF(foreground); ++i)
                GBL_TEST_CALL(EvmuRam_writeProgram(pRam, start + i, foreground[i]));

            EvmuCpu_setPc(pCpu, start);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_PSW, 0);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_SP, 0x81);
            EvmuRam_writeData(pRam, MARKER, timers[high].outerMarker - 1);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IP, timers[high].priority);
            EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, EVMU_SFR_IE_IE7_MASK);
            EvmuRam_writeData(pRam, timers[high].control, timers[high].stopped | timers[high].flag);

            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), timers[high].vector);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x83);

            // Emulate the outer handler's final timer state. Bit 0 of the
            // case mask holds the high source, and bit 1 holds the low.
            for(unsigned rank = 0; rank < GBL_COUNT_OF(timers); ++rank) {
                const unsigned timer = high ^ rank;
                const EvmuWord flag = pending & (1u << rank) ? timers[timer].flag : 0;
                EvmuRam_writeData(pRam, timers[timer].control, timers[timer].stopped | flag);
            }

            EvmuAddress resumePc = timers[high].outerPc;
            EvmuWord marker = timers[high].outerMarker;
            for(unsigned rank = 0; rank < GBL_COUNT_OF(timers); ++rank) {
                if(!(pending & (1u << rank))) continue;
                const unsigned timer = high ^ rank;

                GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1)); // RETI
                GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), resumePc);
                GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x81);
                GBL_TEST_COMPARE(EvmuRam_readData(pRam, MARKER), marker);

                GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1)); // INC
                resumePc += 2;
                ++marker;
                GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), timers[timer].vector);
                GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x83);
                GBL_TEST_COMPARE(EvmuRam_readData(pRam, MARKER), marker);
                const EvmuAddress savedPc = EvmuRam_readData(pRam, 0x82) |
                                            (EvmuRam_readData(pRam, 0x83) << 8);
                GBL_TEST_COMPARE(savedPc, resumePc);
                EvmuRam_writeData(pRam, timers[timer].control, 0);
            }

            // With both flags clear, the return and next INC stay in the foreground.
            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), resumePc);
            GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pDevice), 1));
            GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), resumePc + 2);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_SP), 0x81);
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, MARKER), marker + 1);
        }
    }

    GBL_TEST_CASE_END;
}

GBL_TEST_REGISTER(baseTimerLateLocalEnable,
                  baseTimerSoftwareFlagWrites,
                  baseTimerSharedVectorReentry,
                  pconWritesDeferInterruptAcceptance,
                  nestedInterruptWaitsForBothPconWrites,
                  highPriorityOverflowDuringEntry,
                  timer0LowInterruptFollowsItsFlag,
                  timer0LowInterruptAcrossModeChanges,
                  timer0LongModeCarryAndWrapInterrupts,
                  timer0HighInterruptMasks,
                  timerInterruptArbitration,
                  timer1SharedVectorReentry,
                  timer0InterruptEntryMatchesHardware,
                  lowerPriorityTimerResumesAfterReti,
                  pendingTimersUsePriorityAfterReti);
