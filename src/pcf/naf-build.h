#ifndef PCF_NAF_BUILD_H
#define PCF_NAF_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *pcf_naf_callback_build_policyauthorization_terminate(
        pcf_app_t *app_session, void *data);

#ifdef __cplusplus
}
#endif

#endif /* PCF_NAF_BUILD_H */
