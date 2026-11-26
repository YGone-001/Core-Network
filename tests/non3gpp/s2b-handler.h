#ifndef TEST_NON3GPP_GTP_HANDLE_H
#define TEST_NON3GPP_GTP_HANDLE_H

#include "test-common.h"

#ifdef __cplusplus
extern "C" {
#endif

void test_s2b_handle_create_session_response(
        ogs_gtp_xact_t *xact, test_sess_t *sess,
        ogs_gtp2_create_session_response_t *rsp);
void test_s2b_handle_delete_session_response(
        ogs_gtp_xact_t *xact, test_sess_t *sess,
        ogs_gtp2_delete_session_response_t *rsp);

void test_s2b_handle_create_bearer_request(
        ogs_gtp_xact_t *xact, test_sess_t *sess,
        ogs_gtp2_create_bearer_request_t *req);
void test_s2b_handle_delete_bearer_request(
        ogs_gtp_xact_t *xact, test_sess_t *sess,
        ogs_gtp2_delete_bearer_request_t *req);

#ifdef __cplusplus
}
#endif

#endif /* TEST_NON3GPP_GTP_HANDLE_H */
