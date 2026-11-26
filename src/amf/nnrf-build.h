#ifndef AMF_NNRF_BUILD_H
#define AMF_NNRF_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *amf_nnrf_disc_build_discover(
        char *nrf_id,
        OpenAPI_service_name_e service_name,
        ogs_sbi_discovery_option_t *discovery_option);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NNRF_BUILD_H */
