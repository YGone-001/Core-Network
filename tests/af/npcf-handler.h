#ifndef AF_NPCF_HANDLER_H
#define AF_NPCF_HANDLER_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

void af_npcf_policyauthorization_handle_create(
        af_sess_t *sess, ogs_sbi_message_t *recvmsg);
void af_npcf_policyauthorization_handle_update(
        af_sess_t *sess, ogs_sbi_message_t *recvmsg);

#ifdef __cplusplus
}
#endif

#endif /* AF_NPCF_HANDLER_H */
