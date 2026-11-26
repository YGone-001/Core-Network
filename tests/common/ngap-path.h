#ifndef TEST_NGAP_PATH_H
#define TEST_NGAP_PATH_H

#ifdef __cplusplus
extern "C" {
#endif

void testngap_recv(test_ue_t *test_ue, ogs_pkbuf_t *pkbuf);
void testngap_send_to_nas(test_ue_t *test_ue, NGAP_NAS_PDU_t *nasPdu);

#ifdef __cplusplus
}
#endif

#endif /* TEST_NGAP_PATH_H */
