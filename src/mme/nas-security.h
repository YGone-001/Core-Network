#ifndef NAS_EPS_SECURITY_H
#define NAS_EPS_SECURITY_H

#include "ogs-crypt.h"
#include "mme-context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_pkbuf_t *nas_eps_security_encode(
    mme_ue_t *mme_ue, ogs_nas_eps_message_t *message);
int nas_eps_security_decode(mme_ue_t *mme_ue, 
    ogs_nas_security_header_type_t security_header_type, ogs_pkbuf_t *pkbuf);

#ifdef __cplusplus
}
#endif

#endif /* NAS_EPS_SECURITY_H */

