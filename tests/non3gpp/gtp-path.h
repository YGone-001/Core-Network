#ifndef TEST_NON3GPP_GTP_PATH_H
#define TEST_NON3GPP_GTP_PATH_H

#include "test-common.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_socknode_t *test_epdg_server(uint16_t port);
void test_epdg_close(ogs_socknode_t *node);

ogs_pkbuf_t *test_epdg_read(ogs_socknode_t *node);

void test_s2b_recv(test_sess_t *sess, ogs_pkbuf_t *pkbuf);

int test_s2b_send_create_session_request(test_sess_t *sess, bool handover_ind);
int test_s2b_send_delete_session_request(test_sess_t *sess);

int test_s2b_send_create_bearer_response(
        test_bearer_t *bearer, ogs_gtp_xact_t *xact);
int test_s2b_send_delete_bearer_response(
        test_bearer_t *bearer, ogs_gtp_xact_t *xact);

#ifdef __cplusplus
}
#endif

#endif /* TEST_NON3GPP_GTP_PATH_H */
