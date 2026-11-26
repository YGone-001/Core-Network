#ifndef SMF_BINDING_H
#define SMF_BINDING_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

void smf_bearer_binding(smf_sess_t *sess);
int smf_gtp2_send_create_bearer_request(smf_bearer_t *bearer);
int smf_gtp2_send_update_bearer_request(smf_bearer_t *bearer);

void smf_qos_flow_binding(smf_sess_t *sess);

#ifdef __cplusplus
}
#endif

#endif /* SMF_BINDING_H */
