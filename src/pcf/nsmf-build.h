#ifndef PCF_NSMF_BUILD_H
#define PCF_NSMF_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *pcf_nsmf_callback_build_smpolicycontrol_update(
        pcf_sess_t *sess, void *data);

#ifdef __cplusplus
}
#endif

#endif /* PCF_NSMF_BUILD_H */
