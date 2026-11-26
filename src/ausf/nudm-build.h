#ifndef AUSF_NUDM_BUILD_H
#define AUSF_NUDM_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *ausf_nudm_ueau_build_get(ausf_ue_t *ausf_ue, void *data);
ogs_sbi_request_t *ausf_nudm_ueau_build_result_confirmation_inform(
        ausf_ue_t *ausf_ue, void *data);
ogs_sbi_request_t *ausf_nudm_ueau_build_auth_removal_ind(
        ausf_ue_t *ausf_ue, void *data);

#ifdef __cplusplus
}
#endif

#endif /* AUSF_NUDM_BUILD_H */
