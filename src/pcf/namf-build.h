#ifndef PCF_NAMF_BUILD_H
#define PCF_NAMF_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *pcf_namf_callback_build_am_policy_control(
        pcf_ue_am_t *pcf_ue_am, void *data);

#ifdef __cplusplus
}
#endif

#endif /* PCF_NAMF_BUILD_H */
