#ifndef UPF_N4_BUILD_H
#define UPF_N4_BUILD_H

#include "ogs-gtp.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_pkbuf_t *upf_n4_build_session_establishment_response(uint8_t type,
    upf_sess_t *sess, ogs_pfcp_pdr_t *created_pdr[], int num_of_created_pdr);
ogs_pkbuf_t *upf_n4_build_session_modification_response(uint8_t type,
    upf_sess_t *sess, ogs_pfcp_pdr_t *created_pdr[], int num_of_created_pdr,
    ogs_pfcp_user_plane_report_t *report, const uint8_t *query_ref,
    uint16_t query_ref_len);
void upf_n4_collect_session_deletion_report(upf_sess_t *sess,
    ogs_pfcp_user_plane_report_t *report);
ogs_pkbuf_t *upf_n4_build_session_deletion_response(uint8_t type,
    upf_sess_t *sess);

#ifdef __cplusplus
}
#endif

#endif /* UPF_N4_BUILD_H */
