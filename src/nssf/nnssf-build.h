#ifndef AMF_NNSSF_BUILD_H
#define AMF_NNSSF_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nssf_nnssf_nsselection_param_s {
    struct {
        bool presence;
        ogs_s_nssai_t *snssai;
        OpenAPI_roaming_indication_e roaming_indication;
    } slice_info_for_pdu_session;
    ogs_5gs_tai_t *tai;
} nssf_nnssf_nsselection_param_t;

ogs_sbi_request_t *nssf_nnssf_nsselection_build_get(
        nssf_home_t *home, void *data);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NNSSF_BUILD_H */
