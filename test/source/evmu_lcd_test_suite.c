#include "evmu_lcd_test_suite.h"
#include <gimbal/test/gimbal_test_macros.h>
#include <evmu/hw/evmu_device.h>
#include <evmu/hw/evmu_lcd.h>
#include "../../lib/source/hw/evmu_lcd_.h"
#include <math.h>

#define EVMU_LCD_TEST_SUITE_(self) (GBL_PRIVATE(EvmuLcdTestSuite, self))
#define GBL_SELF_TYPE EvmuLcdTestSuite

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

// Experiment 0383, run 2026-12-04-white-vmu-video-01: the fitted optical
// response is asymmetric. Check the public decorated pixel with filtering off.
// EvmuTicks are nanoseconds; the LCD buffer samples every 6/12 * 199 us.
static EvmuTicks lcdSampleNs_(const EvmuLcd* pLcd) {
    return EvmuLcd_refreshRateTicks(pLcd) *
           EVMU_LCD_SCREEN_REFRESH_DIVISOR * 1000;
}

static void configureGhostingTestLcd_(EvmuLcd* pLcd,
                                      EVMU_LCD_REFRESH_RATE refreshRate)
{
    EvmuLcd_setScreenEnabled(pLcd, GBL_TRUE);
    EvmuLcd_setRefreshEnabled(pLcd, GBL_TRUE);
    EvmuLcd_setRefreshRate(pLcd, refreshRate);
    pLcd->ghostingEnabled = GBL_TRUE;
    pLcd->filterEnabled = GBL_FALSE;
    pLcd->invertColors = GBL_FALSE;
}

GBL_TEST_CASE(lcdGhostingMeasuredStepResponse) {
    EvmuLcd* pLcd = pFixture->pDevice->pLcd;
    GBL_TEST_CALL(EvmuIBehavior_reset(EVMU_IBEHAVIOR(pLcd)));
    EvmuLcd_setPixel(pLcd, 0, 0, GBL_FALSE);
    configureGhostingTestLcd_(pLcd, EVMU_LCD_REFRESH_166HZ);
    GBL_TEST_COMPARE(EvmuLcd_decoratedPixel(pLcd, 0, 0), 255);

    EvmuLcd_setPixel(pLcd, 0, 0, GBL_TRUE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 62500000));
    // The fitted model completes 48%, 85%, 99% of darkening at these times.
    int shade = EvmuLcd_decoratedPixel(pLcd, 0, 0);
    GBL_TEST_VERIFY(shade >= 129 && shade <= 136);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 62500000));
    shade = EvmuLcd_decoratedPixel(pLcd, 0, 0);
    GBL_TEST_VERIFY(shade >= 34 && shade <= 40);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 125000000));
    shade = EvmuLcd_decoratedPixel(pLcd, 0, 0);
    GBL_TEST_VERIFY(shade <= 5);

    // Start lightening from the settled dark rail, not the 250 ms tail.
    pLcd->ghostingEnabled = GBL_FALSE;
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), lcdSampleNs_(pLcd)));
    GBL_TEST_COMPARE(EvmuLcd_decoratedPixel(pLcd, 0, 0), 0);
    pLcd->ghostingEnabled = GBL_TRUE;
    EvmuLcd_setPixel(pLcd, 0, 0, GBL_FALSE);

    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 62500000));
    // The fitted model completes 39%, 71%, 94% of lightening.
    shade = EvmuLcd_decoratedPixel(pLcd, 0, 0);
    GBL_TEST_VERIFY(shade >= 96 && shade <= 103);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 62500000));
    shade = EvmuLcd_decoratedPixel(pLcd, 0, 0);
    GBL_TEST_VERIFY(shade >= 178 && shade <= 185);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 125000000));
    shade = EvmuLcd_decoratedPixel(pLcd, 0, 0);
    GBL_TEST_VERIFY(shade >= 236 && shade <= 243);

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(lcdGhostingPulseRetainsFractionalState) {
    EvmuLcd* pLcd = pFixture->pDevice->pLcd;
    GBL_TEST_CALL(EvmuIBehavior_reset(EVMU_IBEHAVIOR(pLcd)));
    EvmuLcd_setPixel(pLcd, 0, 0, GBL_FALSE);
    configureGhostingTestLcd_(pLcd, EVMU_LCD_REFRESH_166HZ);

    EvmuLcd_setPixel(pLcd, 0, 0, GBL_TRUE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 62500000));
    EvmuLcd_setPixel(pLcd, 0, 0, GBL_FALSE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 62500000));

    // A 62.5 ms pulse reaches about 48% darkness; 62.5 ms of clearing
    // leaves about 22% darkness. A symmetric 100-step ramp clears too fast.
    int shade = EvmuLcd_decoratedPixel(pLcd, 0, 0);
    GBL_TEST_VERIFY(shade >= 195 && shade <= 202);

    EvmuLcd_setPixel(pLcd, 0, 0, GBL_TRUE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 62500000));
    shade = EvmuLcd_decoratedPixel(pLcd, 0, 0);
    GBL_TEST_VERIFY(shade >= 74 && shade <= 82);

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(lcdGhostingUsesMeasuredRampAndTail) {
    EvmuLcd* pLcd = pFixture->pDevice->pLcd;
    GBL_TEST_CALL(EvmuIBehavior_reset(EVMU_IBEHAVIOR(pLcd)));
    // 0383 uses MCR=09, whose LCD scheduler samples every 1.194 ms.
    configureGhostingTestLcd_(pLcd, EVMU_LCD_REFRESH_83HZ);
    const EvmuTicks sampleNs = lcdSampleNs_(pLcd);
    GBL_TEST_COMPARE(sampleNs, 1194000);

    EvmuLcd_setPixel(pLcd, 0, 0, GBL_TRUE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 70 * sampleNs));
    // 83.58 ms is just before the darkening join at 84 ms.
    GBL_TEST_VERIFY(fabs(EVMU_LCD_(pLcd)->pixelBuffer[0][0] -
                         0.6429230769230769) < 1.0e-9);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), sampleNs));
    // 84.774 ms is just after the join, on the exponential tail.
    GBL_TEST_VERIFY(fabs(EVMU_LCD_(pLcd)->pixelBuffer[0][0] -
                         0.6520578821027030) < 1.0e-9);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 33 * sampleNs));
    // 124.176 ms is well into the fitted darkening tail.
    GBL_TEST_VERIFY(fabs(EVMU_LCD_(pLcd)->pixelBuffer[0][0] -
                         0.8522574959974576) < 1.0e-9);

    // Start clearing from fully dark, then straddle its 79 ms join.
    pLcd->ghostingEnabled = GBL_FALSE;
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), sampleNs));
    pLcd->ghostingEnabled = GBL_TRUE;
    EvmuLcd_setPixel(pLcd, 0, 0, GBL_FALSE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 66 * sampleNs));
    GBL_TEST_VERIFY(fabs(EVMU_LCD_(pLcd)->pixelBuffer[0][0] -
                         0.5074750000000000) < 1.0e-9);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), sampleNs));
    GBL_TEST_VERIFY(fabs(EVMU_LCD_(pLcd)->pixelBuffer[0][0] -
                         0.5000507687494096) < 1.0e-9);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 37 * sampleNs));
    GBL_TEST_VERIFY(fabs(EVMU_LCD_(pLcd)->pixelBuffer[0][0] -
                         0.2898322256599210) < 1.0e-9);

    GBL_TEST_CASE_END;
}

GBL_TEST_CASE(lcdGhostingSubdividedUpdatesAndDisabledSnap) {
    EvmuLcd* pLcd = pFixture->pDevice->pLcd;
    GBL_TEST_CALL(EvmuIBehavior_reset(EVMU_IBEHAVIOR(pLcd)));
    EvmuLcd_setPixel(pLcd, 0, 0, GBL_FALSE);
    EvmuDevice* pSecondDevice = GBL_OBJECT_NEW(EvmuDevice);
    GBL_TEST_VERIFY(pSecondDevice);
    EvmuLcd* pSecondLcd = pSecondDevice->pLcd;

    configureGhostingTestLcd_(pLcd, EVMU_LCD_REFRESH_83HZ);
    configureGhostingTestLcd_(pSecondLcd, EVMU_LCD_REFRESH_83HZ);
    EvmuLcd_setPixel(pLcd, 0, 0, GBL_TRUE);
    EvmuLcd_setPixel(pSecondLcd, 0, 0, GBL_TRUE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 125000000));
    for(unsigned i = 0; i < 5; ++i)
        GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pSecondLcd), 25000000));

    GBL_TEST_COMPARE(EvmuLcd_decoratedPixel(pLcd, 0, 0),
                     EvmuLcd_decoratedPixel(pSecondLcd, 0, 0));
    int shade = EvmuLcd_decoratedPixel(pLcd, 0, 0);
    GBL_TEST_VERIFY(shade >= 34 && shade <= 42);

    EvmuLcd_setPixel(pLcd, 0, 0, GBL_FALSE);
    EvmuLcd_setPixel(pSecondLcd, 0, 0, GBL_FALSE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), 62500000));
    for(unsigned i = 0; i < 5; ++i)
        GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pSecondLcd), 12500000));
    GBL_TEST_COMPARE(EvmuLcd_decoratedPixel(pLcd, 0, 0),
                     EvmuLcd_decoratedPixel(pSecondLcd, 0, 0));

    pLcd->ghostingEnabled = GBL_FALSE;
    EvmuLcd_setPixel(pLcd, 0, 0, GBL_TRUE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), lcdSampleNs_(pLcd)));
    GBL_TEST_COMPARE(EvmuLcd_decoratedPixel(pLcd, 0, 0), 0);
    EvmuLcd_setPixel(pLcd, 0, 0, GBL_FALSE);
    GBL_TEST_CALL(EvmuIBehavior_update(EVMU_IBEHAVIOR(pLcd), lcdSampleNs_(pLcd)));
    GBL_TEST_COMPARE(EvmuLcd_decoratedPixel(pLcd, 0, 0), 255);

    GBL_UNREF(pSecondDevice);
    GBL_TEST_CASE_END;
}

GBL_TEST_REGISTER(lcdGhostingMeasuredStepResponse,
                  lcdGhostingPulseRetainsFractionalState,
                  lcdGhostingUsesMeasuredRampAndTail,
                  lcdGhostingSubdividedUpdatesAndDisabledSnap);
