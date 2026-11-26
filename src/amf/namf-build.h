#ifndef AMF_NAMF_BUILD_H
#define AMF_NAMF_BUILD_H

#ifdef __cplusplus
extern "C" {
#endif

#include "context.h"

ogs_sbi_request_t *amf_namf_comm_build_ue_context_transfer(
        amf_ue_t *amf_ue, void *data);
ogs_sbi_request_t *amf_namf_comm_build_registration_status_update(
        amf_ue_t *amf_ue, void *data);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NAMF_BUILD_H */
