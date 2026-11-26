#ifndef PCF_NBSF_BUILD_H
#define PCF_NBSF_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *pcf_nbsf_management_build_register(
        pcf_sess_t *sess, void *data);
ogs_sbi_request_t *pcf_nbsf_management_build_de_register(
        pcf_sess_t *sess, void *data);

#ifdef __cplusplus
}
#endif

#endif /* PCF_NBSF_BUILD_H */
