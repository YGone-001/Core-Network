#ifndef AMF_NNSSF_BUILD_H
#define AMF_NNSSF_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct amf_nnssf_nsselection_param_s {
    struct {
        bool presence;
        ogs_s_nssai_t *snssai;
        OpenAPI_roaming_indication_e roaming_indication;
        ogs_s_nssai_t *home_snssai;
    } slice_info_for_pdu_session;
    ogs_plmn_id_t *home_plmn_id;
    ogs_5gs_tai_t *tai;
} amf_nnssf_nsselection_param_t;

ogs_sbi_request_t *amf_nnssf_nsselection_build_get(
        amf_sess_t *sess, void *data);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NNSSF_BUILD_H */
