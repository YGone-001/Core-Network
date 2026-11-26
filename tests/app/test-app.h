#ifndef TEST_APP_H
#define TEST_APP_H

#include "test-common.h"

#ifdef __cplusplus
extern "C" {
#endif

void test_app_init(void);
void test_app_final(void);

void test_5gc_init(void);
void test_5gc_final(void);

void test_epc_init(void);
void test_epc_final(void);

#ifdef __cplusplus
}
#endif

#endif /* TEST_APP_H */
