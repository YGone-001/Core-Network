#ifndef AMF_NAUSF_HANDLER_H
#define AMF_NAUSF_HANDLER_H

#ifdef __cplusplus
extern "C" {
#endif

#include "context.h"

int amf_nausf_auth_handle_authenticate(
        amf_ue_t *amf_ue, ogs_sbi_message_t *message);
int amf_nausf_auth_handle_authenticate_confirmation(
        amf_ue_t *amf_ue, ogs_sbi_message_t *message);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NAUSF_HANDLER_H */
