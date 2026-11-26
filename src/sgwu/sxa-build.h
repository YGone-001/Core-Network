#ifndef SGWU_SXA_BUILD_H
#define SGWU_SXA_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_pkbuf_t *sgwu_sxa_build_session_establishment_response(uint8_t type,
    sgwu_sess_t *sess, ogs_pfcp_pdr_t *created_pdr[], int num_of_created_pdr);
ogs_pkbuf_t *sgwu_sxa_build_session_modification_response(uint8_t type,
    sgwu_sess_t *sess, ogs_pfcp_pdr_t *created_pdr[], int num_of_created_pdr);
ogs_pkbuf_t *sgwu_sxa_build_session_deletion_response(uint8_t type,
    sgwu_sess_t *sess);

#ifdef __cplusplus
}
#endif

#endif /* SGWU_SXA_BUILD_H */
