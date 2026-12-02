#include <evmu/hw/evmu_address_space.h>
#include "evmu_pic_.h"
#include "evmu_ram_.h"
#include "evmu_device_.h"
#include "../types/evmu_peripheral_.h"

const static EvmuAddress isrAddrLut_[EVMU_IRQ_COUNT] = {
    EVMU_ISR_ADDR_RESET,
    EVMU_ISR_ADDR_EXT_INT0,
    EVMU_ISR_ADDR_EXT_INT1,
    EVMU_ISR_ADDR_EXT_INT2_T0L,
    EVMU_ISR_ADDR_EXT_INT3_TBASE,
    EVMU_ISR_ADDR_T0H,
    EVMU_ISR_ADDR_T1,
    EVMU_ISR_ADDR_SIO0,
    EVMU_ISR_ADDR_SIO1,
    EVMU_ISR_ADDR_RFB,
    EVMU_ISR_ADDR_P3,
    EVMU_ISR_ADDR_11,
    EVMU_ISR_ADDR_12,
    EVMU_ISR_ADDR_13,
    EVMU_ISR_ADDR_14,
    EVMU_ISR_ADDR_15
};

EVMU_EXPORT EvmuAddress EvmuPic_isrAddress(EVMU_IRQ irq) {
    GBL_ASSERT(irq < EVMU_IRQ_COUNT);
    return isrAddrLut_[irq];
}

EVMU_EXPORT void EvmuPic_raiseIrq(EvmuPic* pSelf, EVMU_IRQ irq) {
    EvmuPic_* pSelf_ = EVMU_PIC_(pSelf);
    pSelf_->intReq |= (1u << irq);
}

EVMU_EXPORT size_t EvmuPic_irqsActiveDepth(const EvmuPic* pSelf) {
    EvmuPic_* pSelf_ = EVMU_PIC_(pSelf);
    int depth = 0;
    for(int p = EVMU_IRQ_PRIORITY_HIGHEST; p >= EVMU_IRQ_PRIORITY_LOW; --p) {
        if(pSelf_->intStack[p]) {
            ++depth;
        }
    }
    return depth;
}

EVMU_EXPORT EVMU_IRQ_PRIORITY EvmuPic_irqPriority(const EvmuPic* pSelf, EVMU_IRQ irq) {
    for(int p = EVMU_IRQ_PRIORITY_HIGHEST; p >= EVMU_IRQ_PRIORITY_LOW; --p) {
        uint16_t priorityMask = EvmuPic_irqsEnabledByPriority(pSelf, (EVMU_IRQ_PRIORITY)p);
        if(priorityMask & (1 << irq)) {
            return (EVMU_IRQ_PRIORITY)p;
        }
    }
    return EVMU_IRQ_PRIORITY_NONE;
}

EVMU_EXPORT EvmuIrqMask EvmuPic_irqsEnabledByPriority(const EvmuPic* pSelf, EVMU_IRQ_PRIORITY priority) {
#define INT_MASK_FROM_IP_BIT_(bit, priority, interrupt) \
        ((((pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_IP)] & bit##_MASK) >> bit##_POS) ^ !(priority))) << interrupt;

    EvmuPic_*    pSelf_  = EVMU_PIC_(pSelf);
    EvmuRam_* pRam = pSelf_->pRam;

    uint16_t mask = 0;

    if(priority == EVMU_IRQ_PRIORITY_HIGHEST) {
        if(!(pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_IE)] & EVMU_SFR_IE_IE0_MASK)) {
            mask |= 1 << EVMU_IRQ_EXT_INT0;
        }
        if(!(pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_IE)] & EVMU_SFR_IE_IE1_MASK) &&
                !(pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_IE)] & EVMU_SFR_IE_IE0_MASK)) {
            mask |= 1 << EVMU_IRQ_EXT_INT1;
        }
    } else {
        // IE7 gates both normal priority levels. INT0 and INT1 at highest
        // priority are handled separately above.
        if(pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_IE)] & EVMU_SFR_IE_IE7_MASK) {
            mask |= INT_MASK_FROM_IP_BIT_(EVMU_SFR_IP_P3,   priority, EVMU_IRQ_P3);
            mask |= INT_MASK_FROM_IP_BIT_(EVMU_SFR_IP_SIO1, priority, EVMU_IRQ_SIO1);
            mask |= INT_MASK_FROM_IP_BIT_(EVMU_SFR_IP_SIO0, priority, EVMU_IRQ_SIO0);
            mask |= INT_MASK_FROM_IP_BIT_(EVMU_SFR_IP_T1,   priority, EVMU_IRQ_T1);
            mask |= INT_MASK_FROM_IP_BIT_(EVMU_SFR_IP_T0H,  priority, EVMU_IRQ_T0H);
            mask |= INT_MASK_FROM_IP_BIT_(EVMU_SFR_IP_INT3, priority, EVMU_IRQ_EXT_INT3_TBASE);
            mask |= INT_MASK_FROM_IP_BIT_(EVMU_SFR_IP_INT2, priority, EVMU_IRQ_EXT_INT2_T0L);

            if(priority == EVMU_IRQ_PRIORITY_LOW) {
                //Both interrupts(IE0+IE1) are set to low if IE0 is set to low.
                if(pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_IE)] & EVMU_SFR_IE_IE0_MASK) {
                    mask |= 1 << EVMU_IRQ_EXT_INT0;
                    mask |= 1 << EVMU_IRQ_EXT_INT1;
                }

                if(pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_IE)] & EVMU_SFR_IE_IE1_MASK) {
                    mask |= 1 << EVMU_IRQ_EXT_INT1;
                }
            }
        }
    }
    return mask;
#undef INT_MASK_FROM_IP_BIT_
}

EVMU_EXPORT EvmuIrqMask EvmuPic_irqsActive(const EvmuPic* pSelf) {
    EvmuPic_* pSelf_ = EVMU_PIC_(pSelf);
    EvmuIrqMask activeMask = 0;
    for(int p = EVMU_IRQ_PRIORITY_HIGHEST; p >= EVMU_IRQ_PRIORITY_LOW; --p) {
        activeMask |= pSelf_->intStack[p];
    }
    return activeMask;
}

GblBool EvmuPic__retiInstruction(EvmuPic_* pSelf_) {
    EvmuDevice* pDevice = EvmuPeripheral_device(EVMU_PERIPHERAL(EVMU_PIC_PUBLIC_(pSelf_)));
    EvmuRam* pRam = EVMU_RAM_PUBLIC_(pSelf_->pRam);

    EvmuAddress r = EvmuRam_popStack(pRam) << 8u;
    r |= EvmuRam_popStack(pRam);
    EvmuCpu_setPc(pDevice->pCpu, r);
    pSelf_->processThisInstr = 0;
    for(int p = EVMU_IRQ_PRIORITY_HIGHEST; p >= EVMU_IRQ_PRIORITY_LOW; --p) {
        if(pSelf_->intStack[p]) {
            pSelf_->intStack[p] = 0;
            return 1;
        }
    }
    return 0;
}


static EvmuIrqMask EvmuPic__pendingIrqs_(const EvmuPic_* pSelf_) {
    const EvmuRam_* pRam = pSelf_->pRam;
    const EvmuWord btcr  = pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_BTCR)];
    const EvmuWord t0cnt = pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_T0CNT)];
    const EvmuWord t1cnt = pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_T1CNT)];
    const EvmuWord bt0 = EVMU_SFR_BTCR_INT0_SRC_MASK | EVMU_SFR_BTCR_INT0_REQ_EN_MASK;
    const EvmuWord bt1 = EVMU_SFR_BTCR_INT1_SRC_MASK | EVMU_SFR_BTCR_INT1_REQ_EN_MASK;
    const EvmuWord t0Low  = EVMU_SFR_T0CNT_T0LOVF_MASK | EVMU_SFR_T0CNT_T0LIE_MASK;
    const EvmuWord t0High = EVMU_SFR_T0CNT_P0HOVF_MASK | EVMU_SFR_T0CNT_T0HIE_MASK;
    const EvmuWord t1Low  = EVMU_SFR_T1CNT_T1LOVF_MASK | EVMU_SFR_T1CNT_T1LIE_MASK;
    const EvmuWord t1High = EVMU_SFR_T1CNT_T1HOVF_MASK | EVMU_SFR_T1CNT_T1HIE_MASK;
    EvmuIrqMask pending = pSelf_->intReq;

    // Each source on a shared timer vector is eligible while its own
    // flag and local enable are set.
    if((btcr & bt0) == bt0 || (btcr & bt1) == bt1)
        pending |= 1u << EVMU_IRQ_EXT_INT3_TBASE;
    if((t0cnt & (EVMU_SFR_T0CNT_P0LONG_MASK | t0Low)) == t0Low)
        pending |= 1u << EVMU_IRQ_EXT_INT2_T0L;
    if((t0cnt & t0High) == t0High)
        pending |= 1u << EVMU_IRQ_T0H;
    if((t1cnt & t1Low) == t1Low || (t1cnt & t1High) == t1High)
        pending |= 1u << EVMU_IRQ_T1;

    return pending;
}

static EVMU_IRQ EvmuPic__selectAtPriority_(EvmuPic* pSelf,
                                          EVMU_IRQ_PRIORITY priority,
                                          EvmuIrqMask pending) {
    const EvmuIrqMask eligible = EvmuPic_irqsEnabledByPriority(pSelf, priority) & pending;
    for(unsigned i = 0; i < EVMU_IRQ_COUNT; ++i) {
        if(eligible & (1u << i))
            return (EVMU_IRQ)i;
    }
    return EVMU_IRQ_COUNT;
}

EvmuIrqSelection EvmuPic__selectIrq(EvmuPic* pSelf) {
    EvmuPic_* pSelf_ = EVMU_PIC_(pSelf);
    const EvmuIrqMask pending = EvmuPic__pendingIrqs_(pSelf_);
    const EvmuIrqSelection none = { EVMU_IRQ_COUNT, EVMU_IRQ_PRIORITY_NONE };
    if(!pending)
        return none;

    // With no active handler, check normal priorities from high to low.
    // Only a higher-priority request can preempt an active handler.
    const int topPriority = EvmuPic_irqsActive(pSelf) ?
                            EVMU_IRQ_PRIORITY_HIGHEST : EVMU_IRQ_PRIORITY_HIGH;
    for(int p = topPriority; p >= EVMU_IRQ_PRIORITY_LOW; --p) {
        if(pSelf_->intStack[p]) break;
        const EVMU_IRQ irq = EvmuPic__selectAtPriority_(pSelf, (EVMU_IRQ_PRIORITY)p, pending);
        if(irq != EVMU_IRQ_COUNT) return (EvmuIrqSelection){ irq, (EVMU_IRQ_PRIORITY)p };
    }
    return none;
}

GblBool EvmuPic__serviceIrq(EvmuPic* pSelf, EvmuIrqSelection selection) {
    EvmuPic_* pSelf_ = EVMU_PIC_(pSelf);
    if(!pSelf_->processThisInstr) {
        pSelf_->processThisInstr = GBL_TRUE;
        return GBL_FALSE;
    }
    if(selection.irq == EVMU_IRQ_COUNT)
        return GBL_FALSE;

    EvmuRam* pRam = EVMU_RAM_PUBLIC_(pSelf_->pRam);
    EvmuDevice* pDevice = EvmuPeripheral_device(EVMU_PERIPHERAL(pSelf));
    const EvmuIrqMask mask = 1u << selection.irq;
    const EvmuAddress pc = EvmuCpu_pc(pDevice->pCpu);
    pSelf_->intReq &= ~mask;
    pSelf_->intStack[selection.priority] = mask;
    EvmuRam_pushStack(pRam, pc & 0xff);
    EvmuRam_pushStack(pRam, pc >> 8);
    // The hardware clears HALT on IRQ entry without a guest PCON write.
    pSelf_->pRam->sfr[EVMU_SFR_OFFSET(EVMU_ADDRESS_SFR_PCON)] &= ~EVMU_SFR_PCON_HALT_MASK;
    EvmuCpu_setPc(pDevice->pCpu, EvmuPic_isrAddress(selection.irq));
    return GBL_TRUE;
}

EVMU_EXPORT GblBool EvmuPic_update(EvmuPic* pSelf) {
    return EvmuPic__serviceIrq(pSelf, EvmuPic__selectIrq(pSelf));
}

static GBL_RESULT EvmuPic_IBehavior_update_(EvmuIBehavior* pIBehavior, EvmuTicks ticks) {
    GBL_CTX_BEGIN(NULL);

    GBL_VCALL_DEFAULT(EvmuIBehavior, pFnUpdate, pIBehavior, ticks);

    EvmuPic* pSelf = EVMU_PIC(pIBehavior);
    EvmuPic_* pSelf_ = EVMU_PIC_(pSelf);

    GBL_UNUSED(pSelf_);

    GBL_CTX_END();
}

static GBL_RESULT EvmuPic_IBehavior_reset_(EvmuIBehavior* pIBehavior) {
    GBL_CTX_BEGIN(NULL);

    EvmuPic* pSelf   = EVMU_PIC(pIBehavior);
    EvmuPic_* pSelf_ = EVMU_PIC_(pSelf);

    GBL_VCALL_DEFAULT(EvmuIBehavior, pFnReset, pIBehavior);

    EvmuRam_* pMem = pSelf_->pRam;
    memset(pSelf_, 0, sizeof(EvmuPic_));
    pSelf_->processThisInstr = 1;
    pSelf_->pRam = pMem;

    GBL_CTX_END();
}

static GBL_RESULT EvmuPic_GblObject_constructed_(GblObject* pObject) {
    GBL_CTX_BEGIN(NULL);

    EvmuPic* pSelf   = EVMU_PIC(pObject);
    EvmuPic_* pSelf_ = EVMU_PIC_(pSelf);

    GBL_VCALL_DEFAULT(EvmuPeripheral, base.pFnConstructed, pObject);
    GblObject_setName(pObject, EVMU_PIC_NAME);

    pSelf_->processThisInstr = 1;

    GBL_CTX_END();
}

static GBL_RESULT EvmuPicClass_init_(GblClass* pClass, const void* pUd) {
    GBL_UNUSED(pUd);
    GBL_CTX_BEGIN(NULL);

    GBL_OBJECT_CLASS(pClass)    ->pFnConstructed = EvmuPic_GblObject_constructed_;
    EVMU_IBEHAVIOR_CLASS(pClass)->pFnReset       = EvmuPic_IBehavior_reset_;
    EVMU_IBEHAVIOR_CLASS(pClass)->pFnUpdate      = EvmuPic_IBehavior_update_;

    GBL_CTX_END();
}

EVMU_EXPORT GblType EvmuPic_type(void) {
    static GblType type = GBL_INVALID_TYPE;

    const static GblTypeInfo info = {
        .classSize              = sizeof(EvmuPicClass),
        .pFnClassInit           = EvmuPicClass_init_,
        .instanceSize           = sizeof(EvmuPic),
        .instancePrivateSize    = sizeof(EvmuPic_)
    };

    if GBL_UNLIKELY(!GblType_verify(type)) {
        type = GblType_register(GblQuark_internStatic("EvmuPic"),
                                EVMU_PERIPHERAL_TYPE,
                                &info,
                                GBL_TYPE_FLAG_TYPEINFO_STATIC);
    }

    return type;
}



