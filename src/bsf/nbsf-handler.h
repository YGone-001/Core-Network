#ifndef BSF_NBSF_HANDLER_H
#define BSF_NBSF_HANDLER_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

bool bsf_nbsf_management_handle_pcf_binding(
        bsf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_sbi_message_t *recvmsg);

#ifdef __cplusplus
}
#endif

#endif /* BSF_NBSF_HANDLER_H */
