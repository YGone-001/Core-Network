#ifndef SMF_NAMF_HANDLER_H
#define SMF_NAMF_HANDLER_H

#ifdef __cplusplus
extern "C" {
#endif

#include "context.h"

bool smf_namf_comm_handle_n1_n2_message_transfer(
        smf_sess_t *sess, ogs_sbi_stream_t *stream,
        int state, ogs_sbi_message_t *recvmsg);

bool smf_namf_comm_handle_n1_n2_message_transfer_failure_notify(
        ogs_sbi_stream_t *stream, ogs_sbi_message_t *recvmsg);

#ifdef __cplusplus
}
#endif

#endif /* SMF_NAMF_HANDLER_H */
