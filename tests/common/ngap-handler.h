#ifndef TEST_NGAP_HANDLE_H
#define TEST_NGAP_HANDLE_H

#ifdef __cplusplus
extern "C" {
#endif

void testngap_handle_ng_setup_response(
        test_ue_t *test_ue, ogs_ngap_message_t *message);

void testngap_handle_downlink_nas_transport(
        test_ue_t *test_ue, ogs_ngap_message_t *message);
void testngap_handle_initial_context_setup_request(
        test_ue_t *test_ue, ogs_ngap_message_t *message);
void testngap_handle_ue_release_context_command(
        test_ue_t *test_ue, ogs_ngap_message_t *message);

void testngap_handle_pdu_session_resource_setup_request(
        test_ue_t *test_ue, ogs_ngap_message_t *message);
void testngap_handle_pdu_session_resource_modify_request(
        test_ue_t *test_ue, ogs_ngap_message_t *message);
void testngap_handle_pdu_session_resource_release_command(
        test_ue_t *test_ue, ogs_ngap_message_t *message);

void testngap_handle_handover_request(
        test_ue_t *test_ue, ogs_ngap_message_t *message);
void testngap_handle_handover_command(
        test_ue_t *test_ue, ogs_ngap_message_t *message);
void testngap_handle_handover_preparation_failure(
        test_ue_t *test_ue, ogs_ngap_message_t *message);
void testngap_handle_handover_cancel_ack(
        test_ue_t *test_ue, ogs_ngap_message_t *message);
void testngap_handle_downlink_ran_status_transfer(
        test_ue_t *test_ue, ogs_ngap_message_t *message);

#ifdef __cplusplus
}
#endif

#endif /* TEST_NGAP_HANDLE_H */
