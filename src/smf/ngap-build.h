#ifndef SMF_NGAP_BUILD_H
#define SMF_NGAP_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_pkbuf_t *ngap_build_pdu_session_resource_setup_request_transfer(
        smf_sess_t *sess);

ogs_pkbuf_t *ngap_build_pdu_session_resource_modify_request_transfer(
        smf_sess_t *sess, bool include_gbr);

ogs_pkbuf_t *ngap_build_pdu_session_resource_release_request_transfer(
        smf_sess_t *sess, NGAP_Cause_PR group, long cause);

ogs_pkbuf_t *ngap_build_pdu_session_resource_release_command_transfer(
        smf_sess_t *sess, int state, NGAP_Cause_PR group, long cause);

ogs_pkbuf_t *ngap_build_path_switch_request_ack_transfer(smf_sess_t *sess);

ogs_pkbuf_t *ngap_build_handover_command_transfer(smf_sess_t *sess);

#ifdef __cplusplus
}
#endif

#endif /* SMF_NGAP_BUILD_H */
