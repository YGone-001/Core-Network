#ifndef AF_NBSF_HANDLER_H
#define AF_NBSF_HANDLER_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

void af_nbsf_management_handle_pcf_binding(
        af_sess_t *sess, ogs_sbi_message_t *recvmsg);

#ifdef __cplusplus
}
#endif

#endif /* AF_NBSF_HANDLER_H */
