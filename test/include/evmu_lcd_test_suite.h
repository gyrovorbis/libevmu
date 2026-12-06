#ifndef EVMU_LCD_TEST_SUITE_H
#define EVMU_LCD_TEST_SUITE_H

#include <gimbal/test/gimbal_test_suite.h>

#define EVMU_LCD_TEST_SUITE_TYPE (GBL_TYPEID(EvmuLcdTestSuite))

GBL_DECLS_BEGIN

GBL_CLASS_DERIVE_EMPTY(EvmuLcdTestSuite, GblTestSuite)
GBL_INSTANCE_DERIVE_EMPTY(EvmuLcdTestSuite, GblTestSuite)

GBL_EXPORT GblType EvmuLcdTestSuite_type(void) GBL_NOEXCEPT;

GBL_DECLS_END

#endif
