#ifndef TEST_S1AP_PATH_H
#define TEST_S1AP_PATH_H

#ifdef __cplusplus
extern "C" {
#endif

void tests1ap_recv(test_ue_t *test_ue, ogs_pkbuf_t *pkbuf);
void tests1ap_send_to_nas(test_ue_t *test_ue, S1AP_NAS_PDU_t *nasPdu);

#ifdef __cplusplus
}
#endif

#endif /* TEST_S1AP_PATH_H */
