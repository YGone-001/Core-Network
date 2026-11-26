#ifndef SMF_NSMF_BUILD_H
#define SMF_NSMF_BUILD_H

#include "context.h"
#include "gsmue-message.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *smf_nsmf_pdusession_build_create_data(
        smf_sess_t *sess, void *data);
ogs_sbi_request_t *smf_nsmf_pdusession_build_hsmf_update_data(
        smf_sess_t *sess, void *data);
ogs_sbi_request_t *smf_nsmf_pdusession_build_vsmf_update_data(
        smf_sess_t *sess, void *data);
ogs_sbi_request_t *smf_nsmf_pdusession_build_release_data(
        smf_sess_t *sess, void *data);

ogs_sbi_request_t *smf_nsmf_pdusession_build_status(
        smf_sess_t *sess, void *data);

#ifdef __cplusplus
}
#endif

#endif /* SMF_NSMF_BUILD_H */
