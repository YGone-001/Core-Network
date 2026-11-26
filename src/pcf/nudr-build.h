#ifndef PCF_NUDR_BUILD_H
#define PCF_NUDR_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *pcf_nudr_dr_build_query_am_data(
        pcf_ue_am_t *pcf_ue_am, void *data);

ogs_sbi_request_t *pcf_nudr_dr_build_query_sm_data(
        pcf_sess_t *sess, void *data);

#ifdef __cplusplus
}
#endif

#endif /* PCF_NUDR_BUILD_H */
