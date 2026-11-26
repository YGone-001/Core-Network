#ifndef PCF_NUDR_HANDLER_H
#define PCF_NUDR_HANDLER_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

bool pcf_nudr_dr_handle_query_am_data(
    pcf_ue_am_t *pcf_ue_am,
    ogs_sbi_stream_t *stream, ogs_sbi_message_t *recvmsg);

bool pcf_nudr_dr_handle_query_sm_data(
    pcf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_sbi_message_t *recvmsg);

#ifdef __cplusplus
}
#endif

#endif /* PCF_NUDR_HANDLER_H */
