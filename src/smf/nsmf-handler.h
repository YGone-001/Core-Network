#ifndef SMF_NSMF_HANDLER_H
#define SMF_NSMF_HANDLER_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

bool smf_nsmf_handle_create_sm_context(
    smf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_sbi_message_t *message);
bool smf_nsmf_handle_update_sm_context(
    smf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_sbi_message_t *message);
bool smf_nsmf_handle_release_sm_context(
    smf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_sbi_message_t *message);

bool smf_nsmf_handle_create_data_in_hsmf(
    smf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_sbi_message_t *recvmsg);
bool smf_nsmf_handle_created_data_in_vsmf(
    smf_sess_t *sess, ogs_sbi_message_t *recvmsg);

bool smf_nsmf_handle_update_data_in_hsmf(
    smf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_sbi_message_t *message);
bool smf_nsmf_handle_update_data_in_vsmf(
    smf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_sbi_message_t *message);

bool smf_nsmf_handle_release_data_in_hsmf(
    smf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_sbi_message_t *message);

bool smf_nsmf_callback_handle_sdm_data_change_notify(
    ogs_sbi_stream_t *stream, ogs_sbi_message_t *recvmsg);

#ifdef __cplusplus
}
#endif

#endif /* SMF_NSMF_HANDLER_H */
