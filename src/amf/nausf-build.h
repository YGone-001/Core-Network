#ifndef AMF_NAUSF_BUILD_H
#define AMF_NAUSF_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *amf_nausf_auth_build_authenticate(
        amf_ue_t *amf_ue, void *data);
ogs_sbi_request_t *amf_nausf_auth_build_authenticate_delete(
        amf_ue_t *amf_ue, void *data);
ogs_sbi_request_t *amf_nausf_auth_build_authenticate_confirmation(
        amf_ue_t *amf_ue, void *data);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NAUSF_BUILD_H */
