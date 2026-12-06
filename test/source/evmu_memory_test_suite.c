#include "evmu_memory_test_suite.h"
#include <gimbal/test/gimbal_test_macros.h>
#include <evmu/hw/evmu_device.h>
#include <evmu/hw/evmu_isa.h>
#include <evmu/hw/evmu_sfr.h>
#include <evmu/hw/evmu_address_space.h>
#include <evmu/hw/evmu_wram.h>
#include <evmu/hw/evmu_flash.h>
#include "../../lib/source/hw/evmu_cpu_.h"
#include "../../lib/source/hw/evmu_rom_.h"
#include "../../lib/source/hw/evmu_ram_.h"
#include "../../lib/source/hw/evmu_timers_.h"

#define EVMU_RAM_TEST_SUITE_(instance)  (GBL_PRIVATE(EvmuRamTestSuite, instance))

GBL_DECLARE_STRUCT(EvmuRamTestSuite_) {
    EvmuDevice* pDevice;
    EvmuRam*    pRam;
    EvmuWram*   pWram;
};

GBL_RESULT EvmuRamTestSuite_init_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    pSelf_->pDevice = GBL_OBJECT_NEW(EvmuDevice);
    pSelf_->pRam = pSelf_->pDevice->pRam;
    pSelf_->pWram   = pSelf_->pDevice->pWram;

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_final_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    GBL_UNREF(pSelf_->pDevice);

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_extClockRoundTrip_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuDevice* pDevice = EvmuDevice_create();
    GBL_CTX_VERIFY_POINTER(pDevice);
    EvmuRom* pRom = pDevice->pRom;
    EvmuRam* pRam = pDevice->pRam;
    EvmuCpu* pCpu = pDevice->pCpu;

    // The clock IRQ stub uses NOT1 EXT,0 and JMPF in both directions.
    // Different targets at the same addresses distinguish the two banks.
    const EvmuWord enterRom[] = { 0xb8, 0x0d, EVMU_OPCODE_JMPF, 0x01, 0x30 };
    const EvmuWord leaveRom[] = { 0xb8, 0x0d, EVMU_OPCODE_JMPF, 0x01, 0x39 };
    const EvmuWord wrongJump[] = { EVMU_OPCODE_JMPF, 0x02, 0x00 };
    size_t bytes = sizeof(leaveRom);
    GBL_CTX_VERIFY_CALL(EvmuRom_writeBytes(pRom, 0x0130, leaveRom, &bytes));
    bytes = sizeof(wrongJump);
    GBL_CTX_VERIFY_CALL(EvmuRom_writeBytes(pRom, 0x0102, wrongJump, &bytes));
    bytes = sizeof(enterRom);
    GBL_CTX_VERIFY_CALL(EvmuFlash_writeBytes(pDevice->pFlash, 0x0100, enterRom, &bytes));
    bytes = sizeof(wrongJump);
    GBL_CTX_VERIFY_CALL(EvmuFlash_writeBytes(pDevice->pFlash, 0x0132, wrongJump, &bytes));

    EVMU_ROM_(pRom)->eBiosType = EVMU_BIOS_TYPE_UNKNOWN_IMAGE;
    GBL_CTX_VERIFY_CALL(EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0));
    EvmuCpu_setPc(pCpu, 0x0100);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_PCON, 0);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, 0);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, 0);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1LR, 0);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1HR, 0);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, 0xe0);

    EvmuCpu_* pCpu_ = EVMU_CPU_(pCpu);
    pCpu_->curInstr.encoded.bytes[EVMU_INSTRUCTION_BYTE_OPCODE] = EVMU_OPCODE_NOP;
    pCpu_->curInstr.pFormat = EvmuIsa_format(EVMU_OPCODE_NOP);
    EvmuTimers_update(pDevice->pTimers);
    EvmuTimers_update(pDevice->pTimers);
    const EvmuWord timerStart = EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T1L);

    const struct {
        EvmuPc pc;
        EvmuWord opcode;
        GblBool inRom;
        EvmuWord timer;
    } expected[] = {
        { 0x0102, EVMU_OPCODE_NOT1, GBL_FALSE, 1 },
        { 0x0130, EVMU_OPCODE_JMPF, GBL_TRUE,  3 },
        { 0x0132, EVMU_OPCODE_NOT1, GBL_TRUE,  4 },
        { 0x0139, EVMU_OPCODE_JMPF, GBL_FALSE, 6 },
    };

    // A running timer sees both two-cycle far jumps, including the return.
    for(size_t i = 0; i < GBL_COUNT_OF(expected); ++i) {
        GBL_CTX_VERIFY_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pCpu), 1));
        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), expected[i].pc);
        GBL_TEST_COMPARE(EvmuCpu_opcode(pCpu), expected[i].opcode);
        GBL_TEST_COMPARE(EvmuRom_biosActive(pRom), expected[i].inRom);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_T1L), timerStart + expected[i].timer);
    }

    GBL_CTX_END_BLOCK();
    if(pDevice)
        EvmuDevice_unref(pDevice);
    return GBL_CTX_FRAME_NAME->record.result;
}

GBL_RESULT EvmuRamTestSuite_readIntInvalid_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    GBL_TEST_EXPECT_ERROR();

    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, 0xffff), 0);
    GBL_TEST_COMPARE(GBL_CTX_LAST_RESULT(), GBL_RESULT_ERROR_OUT_OF_RANGE);
    GBL_CTX_CLEAR_LAST_RECORD();

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_writeIntInvalid_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    GBL_TEST_EXPECT_ERROR();

    GBL_TEST_COMPARE(EvmuRam_writeData(pSelf_->pRam, 0xffff, 0xff),
                     GBL_RESULT_ERROR_OUT_OF_RANGE);

    GBL_CTX_CLEAR_LAST_RECORD();
    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_readProgramInvalid_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    GBL_TEST_EXPECT_ERROR();

    GBL_TEST_COMPARE(EvmuRam_readProgram(pSelf_->pRam, EVMU_FLASH_SIZE), 0x0);
    GBL_TEST_COMPARE(GBL_CTX_LAST_RESULT(), GBL_RESULT_ERROR_OUT_OF_RANGE);
    GBL_CTX_CLEAR_LAST_RECORD();

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_writeProgramInvalid_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    GBL_TEST_EXPECT_ERROR();

    GBL_TEST_COMPARE(EvmuRam_writeData(pSelf_->pRam, EVMU_FLASH_SIZE, 0xff),
                     GBL_RESULT_ERROR_OUT_OF_RANGE);
    GBL_CTX_CLEAR_LAST_RECORD();
    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_ramBankChange_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);

    const EvmuWord psw = EvmuRam_viewData(pSelf_->pRam, EVMU_ADDRESS_SFR_PSW);

    EvmuRam_writeData(pSelf_->pRam, 0x0, 0x1);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_PSW, psw & ~EVMU_SFR_PSW_RAMBK0_MASK);
    GBL_TEST_COMPARE(EvmuRam_viewData(pSelf_->pRam, 0x0), 0);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_PSW, psw | EVMU_SFR_PSW_RAMBK0_MASK);
    GBL_TEST_COMPARE(EvmuRam_viewData(pSelf_->pRam, 0x0), 1);

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_extChange_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);

    EvmuRam_writeProgram(pSelf_->pRam, 0x1, 0x1);
    EvmuRam_setProgramSrc(pSelf_->pRam, EVMU_PROGRAM_SRC_ROM);
    GBL_TEST_COMPARE(EvmuRam_readProgram(pSelf_->pRam, 0x1), 0);
    EvmuRam_setProgramSrc(pSelf_->pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0);
    GBL_TEST_COMPARE(EvmuRam_readProgram(pSelf_->pRam, 0x1), 1);

    GBL_CTX_END();
}

static GBL_RESULT EvmuRamTestSuite_extReservedReadback_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    EvmuRam* pRam = pSelf_->pRam;

    GBL_CTX_VERIFY_CALL(EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0));
    // Set bit 3 as the firmware does before running the game from flash.
    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_EXT, 0x09));
    GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_EXT), 0xf9);
    GBL_TEST_COMPARE(EvmuRam_readDataLatch(pRam, EVMU_ADDRESS_SFR_EXT), 0x09);

    GBL_CTX_END();
}
#if 0
static EVMU_RESULT setIrbk_(EvmuRam* pSelf, GblBool irbk0, GblBool irbk1) {
    EvmuWord psw = EvmuRam_readData(pSelf, EVMU_ADDRESS_SFR_PSW);

    psw &= ~(EVMU_SFR_PSW_IRBK0_MASK|EVMU_SFR_PSW_IRBK1_MASK);
    if(irbk0) psw |= EVMU_SFR_PSW_IRBK0_MASK;
    if(irbk1) psw |= EVMU_SFR_PSW_IRBK1_MASK;

    return EvmuRam_writeData(pSelf, EVMU_ADDRESS_SFR_PSW, psw);
}
GBL_RESULT EvmuRamTestSuite_indirectAddressInvalid_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);

    for(uint8_t addr = 0; addr < 0xf; ++addr) {
        EvmuRam_writeData(pSelf_->pRam, addr, addr);

    }

    GBL_CTX_VERIFY_CALL(setIrbk_(pSelf, GBL_FALSE, GBL_FALSE));
    GBL_TEST_COMPARE(EvmuRam_indirectAddress(pSelf, 0), 0x

    GBL_CTX_CLEAR_LAST_RECORD();

    GBL_CTX_END();
}
#endif


GBL_RESULT EvmuRamTestSuite_wramReadInvalid_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);

    GBL_TEST_EXPECT_ERROR();
    GBL_TEST_COMPARE(EvmuWram_readByte(pSelf_->pWram, 0xffff), 0);
    GBL_TEST_COMPARE(GBL_CTX_LAST_RESULT(), GBL_RESULT_ERROR_OUT_OF_RANGE);
    GBL_CTX_CLEAR_LAST_RECORD();

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_wramRead_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    const EvmuWord vsel = EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VSEL);

    // Test with auto-increment + overflow
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VSEL, vsel|EVMU_SFR_VSEL_INCE_MASK);
    GBL_CTX_VERIFY_CALL(EvmuWram_writeByte(pSelf_->pWram, 0x1ff, 0xab));
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD2, 0x1);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD1, 0xff);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VTRBF), 0xab);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD2), 0xfe);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD1), 0x0);

    // Test without auto increment
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VSEL, vsel&~EVMU_SFR_VSEL_INCE_MASK);
    GBL_CTX_VERIFY_CALL(EvmuWram_writeByte(pSelf_->pWram, 0x00, 0xac));
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VTRBF), 0xac);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD2), 0xfe);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD1), 0x0);

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_wramWriteInvalid_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);

    GBL_TEST_EXPECT_ERROR();
    GBL_TEST_COMPARE(EvmuWram_writeByte(pSelf_->pWram, 0xffff, 0),
                     GBL_RESULT_ERROR_OUT_OF_RANGE);
    GBL_CTX_CLEAR_LAST_RECORD();

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_wramWrite_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    const EvmuWord vsel = EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VSEL);

    // Test with auto-increment + overflow
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VSEL, vsel|EVMU_SFR_VSEL_INCE_MASK);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD2, 0x1);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD1, 0xff);
    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VTRBF, 0xcd));
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD2), 0xfe);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD1), 0x0);
    GBL_TEST_COMPARE(EvmuWram_readByte(pSelf_->pWram, 0x1ff), 0xcd);

    // Test without auto-increment
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VSEL, vsel&~EVMU_SFR_VSEL_INCE_MASK);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD2, 0x0);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD1, 0x0);
    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_VTRBF, 0xef));
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD2), 0xfe);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_VRMAD1), 0x0);
    GBL_TEST_COMPARE(EvmuWram_readByte(pSelf_->pWram, 0x0), 0xef);

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_wramBankBitChange_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    EvmuRam* pRam = pSelf_->pRam;
    EvmuWram* pWram = pSelf_->pWram;
    const EvmuWord vsel = EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VSEL);
    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VSEL,
                                         vsel | EVMU_SFR_VSEL_INCE_MASK));

    for(unsigned bank = 0; bank < EVMU_WRAM_BANK_COUNT; ++bank) {
        const EvmuAddress last = bank * EVMU_WRAM_BANK_SIZE + 0xff;
        const EvmuAddress next = (last + 1) % EVMU_WRAM_SIZE;
        GBL_CTX_VERIFY_CALL(EvmuWram_writeByte(pWram, last, 0xa5));
        GBL_CTX_VERIFY_CALL(EvmuWram_writeByte(pWram, next, 0x00));
        GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VRMAD1, 0xff));
        GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VRMAD2, bank ^ 1));

        // A bit instruction reads back the reserved bits before writing VRMAD2.
        GBL_CTX_VERIFY_CALL(EvmuCpu_execute(pSelf_->pDevice->pCpu,
                                          &(const EvmuDecodedInstruction) {
                                              .opcode = bank ? EVMU_OPCODE_SET1 : EVMU_OPCODE_CLR1,
                                              .operands = { .bit = 0, .direct = EVMU_ADDRESS_SFR_VRMAD2 }
                                          }));
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VTRBF), 0xa5);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VRMAD1), 0x00);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VRMAD2) & 1, bank ^ 1);
        GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VTRBF, 0x5a));
        GBL_TEST_COMPARE(EvmuWram_readByte(pWram, next), 0x5a);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VRMAD1), 0x01);
    }

    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VSEL, vsel));
    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_wramReadModifyWrite_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    EvmuRam* pRam = pSelf_->pRam;
    EvmuWram* pWram = pSelf_->pWram;
    const EvmuWord vsel = EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VSEL);
    static const struct {
        EvmuWord opcode;
        EvmuWord start;
        EvmuWord expected;
        EvmuWord bit;
    } cases[] = {
        { EVMU_OPCODE_INC,  0xa5, 0xa6, 0 },
        { EVMU_OPCODE_DEC,  0xa5, 0xa4, 0 },
        { EVMU_OPCODE_DBNZ, 0x02, 0x01, 0 },
        { EVMU_OPCODE_SET1, 0x35, 0xb5, 7 },
        { EVMU_OPCODE_CLR1, 0xb5, 0x35, 7 },
        { EVMU_OPCODE_NOT1, 0xad, 0xa5, 3 },
        { EVMU_OPCODE_XCH,  0xa5, 0xc7, 0 }
    };

    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VSEL, EVMU_SFR_VSEL_INCE_MASK);
    for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const EvmuAddress start = i % 2 == 0 ? 0x0ff : 0x1ff;
        const EvmuAddress next = (start + 1) & 0x1ff;
        EvmuWram_writeByte(pWram, start, cases[i].start);
        EvmuWram_writeByte(pWram, next, 0x6b);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VRMAD1, start & 0xff);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VRMAD2, start >> 8);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_ACC, 0xc7);

        const EvmuDecodedInstruction op = {
            .opcode = cases[i].opcode,
            .operands = { .direct = EVMU_ADDRESS_SFR_VTRBF, .bit = cases[i].bit }
        };
        GBL_CTX_VERIFY_CALL(EvmuCpu_execute(pSelf_->pDevice->pCpu, &op));

        GBL_TEST_COMPARE(EvmuWram_readByte(pWram, start), cases[i].expected);
        GBL_TEST_COMPARE(EvmuWram_readByte(pWram, next), 0x6b);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VRMAD1), next & 0xff);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VRMAD2), 0xfe | (next >> 8));
        if(cases[i].opcode == EVMU_OPCODE_XCH)
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_ACC), cases[i].start);
    }
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VSEL, vsel);
    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_wramBpc_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    EvmuRam* pRam = pSelf_->pRam;
    EvmuWram* pWram = pSelf_->pWram;
    const EvmuWord vsel = EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VSEL);
    const EvmuAddress initialPc = EvmuCpu_pc(pSelf_->pDevice->pCpu);
    static const struct {
        EvmuAddress start;
        EvmuWord bit;
        GblBool increment;
        EvmuWord first;
        EvmuWord second;
        EvmuWord expectedFirst;
        EvmuWord expectedSecond;
        GblBool taken;
    } cases[] = {
        { 0x0ff, 0, GBL_TRUE,  0xa5, 0x5b, 0xa5, 0x5a, GBL_TRUE  },
        { 0x0ff, 0, GBL_TRUE,  0xa4, 0x5b, 0xa4, 0x5b, GBL_FALSE },
        { 0x1ff, 3, GBL_TRUE,  0xad, 0x6d, 0xad, 0x65, GBL_TRUE  },
        { 0x1ff, 7, GBL_TRUE,  0x35, 0xeb, 0x35, 0xeb, GBL_FALSE },
        { 0x1ff, 7, GBL_FALSE, 0xb5, 0xeb, 0x35, 0xeb, GBL_TRUE  }
    };
    for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const EvmuAddress start = cases[i].start;
        const EvmuAddress next = (start + 1) & 0x1ff;
        const EvmuAddress end = cases[i].increment ? (start + 2) & 0x1ff : start;
        EvmuWram_writeByte(pWram, start, cases[i].first);
        EvmuWram_writeByte(pWram, next, cases[i].second);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VRMAD1, start & 0xff);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VRMAD2, start >> 8);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VSEL, cases[i].increment ? EVMU_SFR_VSEL_INCE_MASK : 0);
        const EvmuAddress pc = EvmuCpu_pc(pSelf_->pDevice->pCpu);

        const EvmuDecodedInstruction bpc = {
            .opcode = EVMU_OPCODE_BPC,
            .operands = { .direct = EVMU_ADDRESS_SFR_VTRBF, .bit = cases[i].bit, .relative8 = 2 }
        };
        GBL_CTX_VERIFY_CALL(EvmuCpu_execute(pSelf_->pDevice->pCpu, &bpc));

        GBL_TEST_COMPARE(EvmuCpu_pc(pSelf_->pDevice->pCpu), pc + (cases[i].taken ? 2 : 0));
        GBL_TEST_COMPARE(EvmuWram_readByte(pWram, start), cases[i].expectedFirst);
        GBL_TEST_COMPARE(EvmuWram_readByte(pWram, next), cases[i].expectedSecond);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VRMAD1), end & 0xff);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_VRMAD2), 0xfe | (end >> 8));
    }
    EvmuCpu_setPc(pSelf_->pDevice->pCpu, initialPc);
    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VSEL, vsel);
    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_xramBankChangeInvalid_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);

    GBL_TEST_EXPECT_ERROR();
    GBL_TEST_COMPARE(EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_XBNK, 3),
                     GBL_RESULT_ERROR_OUT_OF_RANGE);
    GBL_CTX_CLEAR_LAST_RECORD();

    GBL_CTX_END();
}

static GBL_RESULT EvmuRamTestSuite_bpcTimer1CountReload_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    EvmuDevice* pDevice = pSelf_->pDevice;
    EvmuCpu* pCpu = pDevice->pCpu;
    GBL_CTX_VERIFY_CALL(EvmuIBehavior_reset(EVMU_IBEHAVIOR(pDevice)));
    const EvmuAddress pc = 0x0200;
    const int branchOffset = 4;
    // Reproduce the taken BPC cases with a running count and an
    // independently seeded reload. Include the opposite bit mismatch.
    const struct {
        EvmuAddress counter;
        EvmuWord control;
        EvmuWord low;
        EvmuWord high;
        EvmuWord bit;
        EvmuWord initialReload;
        GblBool taken;
        unsigned cyclesToOverflow;
        EvmuWord finalReload;
    } cases[] = {
        { EVMU_ADDRESS_SFR_T1L, 0x40, 0xcb, 0x00, 7, 0x2a, GBL_TRUE,  0x35, 0x4b },
        { EVMU_ADDRESS_SFR_T1H, 0x80, 0x00, 0xca, 7, 0x2a, GBL_TRUE,  0x36, 0x4a },
        { EVMU_ADDRESS_SFR_T1H, 0xe0, 0xff, 0xff, 0, 0x2a, GBL_TRUE,  0x01, 0xfe },
        { EVMU_ADDRESS_SFR_T1L, 0x40, 0x64, 0x00, 7, 0xaa, GBL_FALSE, 0x9c, 0xaa },
    };
    EvmuRam* pRam = pSelf_->pRam;
    EvmuTimers* pTimers = pDevice->pTimers;

    EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_IE, 0x00);
    for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
        const EvmuAddress counter = cases[i].counter;
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, 0x00);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1LR, cases[i].low);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1HR, cases[i].high);
        EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_T1CNT, cases[i].control);
        EvmuRam_writeData(pRam, counter, cases[i].initialReload);
        const EvmuWord liveCount = EvmuRam_readData(pRam, counter);

        EvmuCpu_setPc(pCpu, pc);
        GBL_CTX_VERIFY_CALL(EvmuCpu_execute(pCpu,
                                            &(const EvmuDecodedInstruction) {
                                                .opcode = EVMU_OPCODE_BPC,
                                                .operands = {
                                                    .direct = counter,
                                                    .bit = cases[i].bit,
                                                    .relative8 = branchOffset
                                                }
                                            }));
        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), pc + (cases[i].taken? branchOffset : 0));
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, counter), liveCount);

        // The public control write starts with one idle cycle.
        EvmuTimers__advance(pTimers, cases[i].cyclesToOverflow + 1);
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, counter), cases[i].finalReload);
    }

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_xramBankChange_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);

    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_XBNK, 0);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_XBNK), 0xfc);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SEGMENT_XRAM_BASE, 1);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_XBNK, 1);
    const EvmuWord bank = EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SFR_XBNK);
    GBL_TEST_COMPARE(bank, 0xfd);
    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_XBNK, bank));
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SEGMENT_XRAM_BASE), 0);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SEGMENT_XRAM_BASE, 2);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_XBNK, 2);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SEGMENT_XRAM_BASE), 0);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SEGMENT_XRAM_BASE, 3);
    EvmuRam_writeData(pSelf_->pRam, EVMU_ADDRESS_SFR_XBNK, 0);
    GBL_TEST_COMPARE(EvmuRam_readData(pSelf_->pRam, EVMU_ADDRESS_SEGMENT_XRAM_BASE), 1);

    GBL_CTX_END();
}


static GBL_RESULT EvmuRamTestSuite_xramAccessGate_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    EvmuRam* pRam = pSelf_->pRam;
    EvmuCpu* pCpu = pSelf_->pDevice->pCpu;
    const EvmuAddress target = 0x182;
    const EvmuWord displaySettings[] = { 0x00, EVMU_SFR_VCCR_VCCR7_MASK };
    const EvmuDecodedInstruction read = {
        .opcode = EVMU_OPCODE_LD, .operands = { .direct = target }
    };
    const EvmuDecodedInstruction exchange = {
        .opcode = EVMU_OPCODE_XCH_IND, .operands = { .indirect = 2 }
    };

    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_PSW, 0));
    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, 2, 0x82)); // R2 addresses 0x182.
    for(EvmuWord bank = 0; bank < 2; ++bank) {
        GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_XBNK, bank));
        for(size_t i = 0; i < GBL_COUNT_OF(displaySettings); ++i) {
            const EvmuWord display = displaySettings[i];
            GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VCCR, display));
            GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, target, 0xa6));

            GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VCCR,
                                                 display | EVMU_SFR_VCCR_VCCR6_MASK));
            GBL_CTX_VERIFY_CALL(EvmuCpu_execute(pCpu, &read));
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_ACC), 0xff);

            GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_ACC, 0xc7));
            GBL_CTX_VERIFY_CALL(EvmuCpu_execute(pCpu, &exchange));
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_ACC), 0xff);

            GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_VCCR, display));
            GBL_CTX_VERIFY_CALL(EvmuCpu_execute(pCpu, &read));
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_ACC), 0xa6);
        }
    }
    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_XBNK, 0));

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_xramLayout_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    EvmuRam* pRam = pSelf_->pRam;
    EvmuLcd* pLcd = pSelf_->pDevice->pLcd;
    const struct { EvmuAddress address; unsigned writableBanks; } cases[] = {
        { 0x18b, 0x7 }, { 0x18c, 0x0 }, { 0x18f, 0x0 }, { 0x190, 0x7 },
        { 0x1a3, 0x7 }, { 0x1a4, 0x3 }, { 0x1b3, 0x7 }, { 0x1b4, 0x3 },
        { 0x1fb, 0x3 }, { 0x1fc, 0x0 },
    };

    for(EvmuWord bank = 0; bank < EVMU_ADDRESS_SEGMENT_XRAM_BANKS; ++bank) {
        GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_XBNK, bank));
        for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            const EvmuWord value = 0x40 + bank + 3 * i;
            const GblBool mapped = (cases[i].writableBanks & (1u << bank)) != 0;
            pLcd->screenChanged = GBL_FALSE;
            GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, cases[i].address, value));
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, cases[i].address), mapped ? value : 0xff);
            if(!mapped)
                GBL_TEST_COMPARE(pLcd->screenChanged, GBL_FALSE);
        }
    }

    // Revisit each bank after the others have received distinct values.
    for(EvmuWord bank = 0; bank < EVMU_ADDRESS_SEGMENT_XRAM_BANKS; ++bank) {
        GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_XBNK, bank));
        for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            const GblBool mapped = (cases[i].writableBanks & (1u << bank)) != 0;
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, cases[i].address), mapped ? 0x40 + bank + 3 * i : 0xff);
        }
    }
    GBL_CTX_VERIFY_CALL(EvmuRam_writeData(pRam, EVMU_ADDRESS_SFR_XBNK, EVMU_XRAM_BANK_LCD_TOP));

    GBL_CTX_END();
}

GBL_RESULT EvmuRamTestSuite_timerRegisterGaps_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRam* pRam = EVMU_RAM_TEST_SUITE_(pSelf)->pRam;
    const EvmuAddress addresses[] = { 0x116, 0x117, 0x119, 0x11e, 0x11f };
    for(size_t i = 0; i < sizeof(addresses) / sizeof(addresses[0]); ++i)
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, addresses[i]), 0xff);

    GBL_CTX_END();
}

static GBL_RESULT EvmuRamTestSuite_rrHardwareWriteReadback_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_CTX_BEGIN(pCtx);

    EvmuRamTestSuite_* pSelf_ = EVMU_RAM_TEST_SUITE_(pSelf);
    EvmuRam* pRam = pSelf_->pRam;
    EvmuCpu* pCpu = pSelf_->pDevice->pCpu;
    const EvmuAddress rrAddresses[] = { 0x168, 0x169, 0x16a, 0x16b };
    const EvmuWord rrValues[] = { 0x00, 0x00, 0x00, 0x21 };
    enum { ramCanary = 0x22, delayIterations = 127 };

    // Seed the RR values before testing firmware writes to the protected
    // bits. The RAM control checks that an ordinary store takes effect.
    const struct {
        EvmuAddress address;
        EvmuWord mask;
        EvmuWord before;
        EvmuWord attempted;
        EvmuWord readback;
    } trials[] = {
        { ramCanary, 0x01, 0x5a, 0x5b, 0x5b },
        { 0x168,     0x04, 0x00, 0x04, 0x00 },
        { 0x169,     0x01, 0x00, 0x01, 0x00 },
        { 0x16a,     0x01, 0x00, 0x01, 0x00 },
        { 0x16b,     0x08, 0x21, 0x29, 0x21 },
    };

    GBL_CTX_VERIFY_CALL(EvmuIBehavior_reset(EVMU_IBEHAVIOR(pSelf_->pDevice)));
    GBL_CTX_VERIFY_CALL(EvmuRam_setProgramSrc(pRam, EVMU_PROGRAM_SRC_FLASH_BANK_0));
    for(size_t rr = 0; rr < GBL_COUNT_OF(rrAddresses); ++rr)
        EVMU_RAM_(pRam)->sfr[EVMU_SFR_OFFSET(rrAddresses[rr])] = rrValues[rr];

    for(size_t i = 0; i < GBL_COUNT_OF(trials); ++i) {
        const EvmuWord highBit = trials[i].address >> 8;
        const EvmuWord lowByte = (EvmuWord)trials[i].address;
        const EvmuWord program[] = {
            EVMU_OPCODE_MOV, ramCanary, 0x5a,
            EVMU_OPCODE_LD | highBit, lowByte,
            EVMU_OPCODE_XORI, trials[i].mask,
            EVMU_OPCODE_ST | highBit, lowByte,
            EVMU_OPCODE_LD | highBit, lowByte,
            EVMU_OPCODE_MOV | 1, (EvmuWord)EVMU_ADDRESS_SFR_C, delayIterations,
            EVMU_OPCODE_DBNZ | 1, (EvmuWord)EVMU_ADDRESS_SFR_C, 0xfd, // branch to itself
        };
        for(size_t byte = 0; byte < sizeof(program); ++byte)
            GBL_CTX_VERIFY_CALL(EvmuRam_writeProgram(pRam, byte, program[byte]));

        for(size_t rr = 0; rr < GBL_COUNT_OF(rrAddresses); ++rr)
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, rrAddresses[rr]), rrValues[rr]);

        EvmuCpu_setPc(pCpu, 0);
        GBL_CTX_VERIFY_CALL(EvmuCpu_runNext(pCpu)); // Initialize RAM control.
        GBL_CTX_VERIFY_CALL(EvmuCpu_runNext(pCpu)); // Initial load.
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_ACC), trials[i].before);
        GBL_CTX_VERIFY_CALL(EvmuCpu_runNext(pCpu)); // Compute the attempted value.
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_ACC), trials[i].attempted);
        GBL_CTX_VERIFY_CALL(EvmuCpu_runNext(pCpu)); // Store.
        GBL_CTX_VERIFY_CALL(EvmuCpu_runNext(pCpu)); // Immediate load.
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_ACC), trials[i].readback);

        for(size_t rr = 0; rr < GBL_COUNT_OF(rrAddresses); ++rr)
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, rrAddresses[rr]), rrValues[rr]);

        GBL_CTX_VERIFY_CALL(EvmuCpu_runNext(pCpu)); // Initialize delay counter.
        for(unsigned step = 0; step < delayIterations; ++step)
            GBL_CTX_VERIFY_CALL(EvmuCpu_runNext(pCpu));
        GBL_TEST_COMPARE(EvmuCpu_pc(pCpu), sizeof(program));
        GBL_TEST_COMPARE(EvmuRam_readData(pRam, EVMU_ADDRESS_SFR_C), 0);

        for(size_t rr = 0; rr < GBL_COUNT_OF(rrAddresses); ++rr)
            GBL_TEST_COMPARE(EvmuRam_readData(pRam, rrAddresses[rr]), rrValues[rr]);
    }

    GBL_CTX_END();
}

static GBL_RESULT EvmuRamTestSuite_memoryDirtyProperties_(GblTestSuite* pSelf, GblContext* pCtx) {
    GBL_UNUSED(pSelf);
    GBL_CTX_BEGIN(pCtx);

    EvmuDevice* pDevice = EvmuDevice_create();
    GBL_CTX_VERIFY_POINTER(pDevice);
    GblBool romChanged = GBL_TRUE;
    GBL_CTX_VERIFY_CALL(GblObject_property(GBL_OBJECT(pDevice->pRom), "dataChanged", &romChanged));
    GBL_TEST_COMPARE(romChanged, GBL_FALSE);

    const struct {
        EvmuIMemory* pMemory;
        GblBool* pDirty;
    } cases[] = {
        { EVMU_IMEMORY(pDevice->pWram),    &pDevice->pWram->dataChanged },
        { EVMU_IMEMORY(pDevice->pFlash),   &pDevice->pFlash->dataChanged },
        { EVMU_IMEMORY(pDevice->pFileMgr), &EVMU_FLASH(pDevice->pFileMgr)->dataChanged },
        { EVMU_IMEMORY(pDevice->pRam),     &pDevice->pRam->dataChanged },
        { EVMU_IMEMORY(pDevice->pRom),     &EVMU_ROM_(pDevice->pRom)->dataChanged },
    };

    for(size_t i = 0; i < GBL_COUNT_OF(cases); ++i) {
        GblBool changed = GBL_TRUE;
        GblObject* pObject = GBL_OBJECT(cases[i].pMemory);
        const EvmuWord value = (EvmuWord)(0x70 + i);

        GBL_CTX_VERIFY_CALL(GblObject_setProperty(pObject, "dataChanged", GBL_FALSE));
        GBL_CTX_VERIFY_CALL(GblObject_property(pObject, "dataChanged", &changed));
        GBL_TEST_COMPARE(changed, GBL_FALSE);
        GBL_TEST_COMPARE(*cases[i].pDirty, GBL_FALSE);
        GBL_CTX_VERIFY_CALL(GblObject_setProperty(pObject, "name", "memoryDirtyProperties"));
        GBL_TEST_COMPARE(*cases[i].pDirty, GBL_FALSE);

        GBL_CTX_VERIFY_CALL(EvmuIMemory_writeByte(cases[i].pMemory, 0x20, value));
        GBL_TEST_COMPARE(EvmuIMemory_readByte(cases[i].pMemory, 0x20), value);
        GBL_CTX_VERIFY_CALL(GblObject_property(pObject, "dataChanged", &changed));
        GBL_TEST_COMPARE(changed, GBL_TRUE);
        GBL_TEST_COMPARE(*cases[i].pDirty, GBL_TRUE);

        GBL_CTX_VERIFY_CALL(GblObject_setProperty(pObject, "dataChanged", GBL_FALSE));
        GBL_CTX_VERIFY_CALL(GblObject_property(pObject, "dataChanged", &changed));
        GBL_TEST_COMPARE(changed, GBL_FALSE);
        GBL_TEST_COMPARE(*cases[i].pDirty, GBL_FALSE);
    }

    EvmuDevice_unref(pDevice);
    pDevice = EvmuDevice_create();
    GBL_CTX_VERIFY_POINTER(pDevice);
    GblBool changed = GBL_FALSE;
    GBL_CTX_VERIFY_CALL(GblObject_setProperty(GBL_OBJECT(pDevice->pFileMgr), "dataChanged", GBL_FALSE));
    GBL_CTX_VERIFY_CALL(EvmuIMemory_writeByte(EVMU_IMEMORY(pDevice->pFileMgr), 0x20, 0x85));
    GBL_CTX_VERIFY_CALL(GblObject_property(GBL_OBJECT(pDevice->pFileMgr), "dataChanged", &changed));
    GBL_TEST_COMPARE(changed, GBL_TRUE);

    GBL_CTX_END_BLOCK();
    if(pDevice)
        EvmuDevice_unref(pDevice);
    return GBL_CTX_FRAME_NAME->record.result;
}

GBL_EXPORT GblType EvmuRamTestSuite_type(void) {
    static GblType type = GBL_INVALID_TYPE;

    const static GblTestCase cases[] = {
        { "extClockRoundTrip",      EvmuRamTestSuite_extClockRoundTrip_     },
        { "readIntInvalid",        EvmuRamTestSuite_readIntInvalid_        },
        { "writeIntInvalid",       EvmuRamTestSuite_writeIntInvalid_       },
        { "readProgramInvalid",    EvmuRamTestSuite_readProgramInvalid_    },
        { "writeProgramInvalid",   EvmuRamTestSuite_writeProgramInvalid_   },
        { "ramBankChange",         EvmuRamTestSuite_ramBankChange_         },
        { "extChanged",            EvmuRamTestSuite_extChange_             },
        { "extReservedReadback",   EvmuRamTestSuite_extReservedReadback_   },
        { "wramReadInvalid",       EvmuRamTestSuite_wramReadInvalid_       },
        { "wramRead",              EvmuRamTestSuite_wramRead_              },
        { "wramWriteInvalid",      EvmuRamTestSuite_writeIntInvalid_       },
        { "wramWrite",             EvmuRamTestSuite_wramWrite_             },
        { "wramBankBitChange",     EvmuRamTestSuite_wramBankBitChange_     },
        { "wramReadModifyWrite",  EvmuRamTestSuite_wramReadModifyWrite_  },
        { "wramBpc",              EvmuRamTestSuite_wramBpc_              },
        { "xramBankChangeInvalid", EvmuRamTestSuite_xramBankChangeInvalid_ },
        { "xramBankChange",        EvmuRamTestSuite_xramBankChange_        },
        { "xramAccessGate",        EvmuRamTestSuite_xramAccessGate_        },
        { "xramLayout",            EvmuRamTestSuite_xramLayout_            },
        { "timerRegisterGaps",     EvmuRamTestSuite_timerRegisterGaps_     },
        { "rrHardwareWriteReadback", EvmuRamTestSuite_rrHardwareWriteReadback_ },
        { "bpcTimer1CountReload", EvmuRamTestSuite_bpcTimer1CountReload_ },
        { "memoryDirtyProperties", EvmuRamTestSuite_memoryDirtyProperties_ },
        { NULL,                    NULL                                       },
    };

    const static GblTestSuiteVTable vTable = {
        .pFnSuiteInit   = EvmuRamTestSuite_init_,
        .pFnSuiteFinal  = EvmuRamTestSuite_final_,
        .pCases         = cases
    };

    if(type == GBL_INVALID_TYPE) {
        GBL_CTX_BEGIN(NULL);

        type = GblTestSuite_register(GblQuark_internStatic("EvmuRamTestSuite"),
                                     &vTable,
                                     sizeof(EvmuRamTestSuite),
                                     sizeof(EvmuRamTestSuite_),
                                     GBL_TYPE_FLAGS_NONE);
        GBL_CTX_VERIFY_LAST_RECORD();

        GBL_CTX_END_BLOCK();
    }

    return type;
}
