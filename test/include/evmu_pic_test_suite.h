#ifndef EVMU_PIC_TEST_SUITE_H
#define EVMU_PIC_TEST_SUITE_H

#include <gimbal/test/gimbal_test_suite.h>

GBL_DECLS_BEGIN

GBL_CLASS_DERIVE_EMPTY   (EvmuPicTestSuite, GblTestSuite)
GBL_INSTANCE_DERIVE_EMPTY(EvmuPicTestSuite, GblTestSuite)

GBL_EXPORT GblType EvmuPicTestSuite_type(void) GBL_NOEXCEPT;

GBL_DECLS_END

#endif
