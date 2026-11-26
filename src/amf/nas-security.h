#ifndef NAS_5GS_SECURITY_H
#define NAS_5GS_SECURITY_H

#include "ogs-crypt.h"
#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_pkbuf_t *nas_5gs_security_encode(
    amf_ue_t *amf_ue, ogs_nas_5gs_message_t *message);
int nas_5gs_security_decode(amf_ue_t *amf_ue, 
    ogs_nas_security_header_type_t security_header_type, ogs_pkbuf_t *pkbuf);

#ifdef __cplusplus
}
#endif

#endif /* NAS_5GS_SECURITY_H */

