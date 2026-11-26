#ifndef TEST_S1AP_HANDLE_H
#define TEST_S1AP_HANDLE_H

#ifdef __cplusplus
extern "C" {
#endif

void tests1ap_handle_s1_setup_response(ogs_s1ap_message_t *message);
void tests1ap_handle_downlink_nas_transport(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_initial_context_setup_request(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_ue_release_context_command(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_e_rab_setup_request(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_e_rab_modify_request(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_e_rab_release_command(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);

void tests1ap_handle_path_switch_request_ack(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_handover_request(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_handover_command(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_handover_preparation_failure(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_handover_cancel_ack(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);
void tests1ap_handle_mme_status_transfer(
        test_ue_t *test_ue, ogs_s1ap_message_t *message);

#ifdef __cplusplus
}
#endif

#endif /* TEST_S1AP_HANDLE_H */
