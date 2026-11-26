#ifndef TEST_FD_PATH_H
#define TEST_FD_PATH_H

#ifdef __cplusplus
extern "C" {
#endif

#include "ogs-diameter-cx.h"
#include "ogs-diameter-s6a.h"
#include "ogs-diameter-swx.h"

#include "ogs-diameter-rx.h"
#include "ogs-diameter-s6b.h"

int test_fd_init(void);
void test_fd_final(void);

int test_swx_init(void);
void test_swx_final(void);

void test_swx_send(test_sess_t *sess, bool handover_ind,
        int (*gtp_send)(test_sess_t *sess, bool handover_ind));

int test_s6b_init(void);
void test_s6b_final(void);

#ifdef __cplusplus
}
#endif

#endif /* TEST_FD_PATH_H */

