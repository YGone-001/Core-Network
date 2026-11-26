#ifndef AMF_NUDM_BUILD_H
#define AMF_NUDM_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *amf_nudm_uecm_build_registration(
        amf_ue_t *amf_ue, void *data);
ogs_sbi_request_t *amf_nudm_uecm_build_registration_delete(
        amf_ue_t *amf_ue, void *data);
ogs_sbi_request_t *amf_nudm_sdm_build_get(amf_ue_t *amf_ue, void *data);
ogs_sbi_request_t *amf_nudm_sdm_build_subscription(
        amf_ue_t *amf_ue, void *data);
ogs_sbi_request_t *amf_nudm_sdm_build_subscription_delete(
        amf_ue_t *amf_ue, void *data);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NUDM_BUILD_H */
