#ifndef TEST_GSM_HANDLE_H
#define TEST_GSM_HANDLE_H

#ifdef __cplusplus
extern "C" {
#endif

void testgsm_handle_pdu_session_establishment_accept(test_sess_t *sess,
        ogs_nas_5gs_pdu_session_establishment_accept_t
            *pdu_session_establishment_accept);
void testgsm_handle_pdu_session_modification_command(test_sess_t *sess,
        ogs_nas_5gs_pdu_session_modification_command_t
            *pdu_session_modification_command);

#ifdef __cplusplus
}
#endif

#endif /* TEST_GSM_HANDLE_H */
