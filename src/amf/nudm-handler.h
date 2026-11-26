#ifndef AMF_NUDM_HANDLER_H
#define AMF_NUDM_HANDLER_H

#ifdef __cplusplus
extern "C" {
#endif

#include "context.h"

int amf_nudm_sdm_handle_provisioned(
        amf_ue_t *amf_ue, int state, ogs_sbi_message_t *recvmsg);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NUDM_HANDLER_H */
