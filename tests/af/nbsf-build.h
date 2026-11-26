#ifndef AF_NBSF_BUILD_H
#define AF_NBSF_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *af_nbsf_management_build_discover(
        af_sess_t *sess, void *data);

#ifdef __cplusplus
}
#endif

#endif /* AF_NBSF_BUILD_H */
