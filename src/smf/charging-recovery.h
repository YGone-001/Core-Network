#ifndef SMF_CHARGING_RECOVERY_H
#define SMF_CHARGING_RECOVERY_H

#include "ogs-pfcp.h"
#include "nchf.h"

#ifdef __cplusplus
extern "C" {
#endif

void smf_charging_recovery_start(ogs_pfcp_node_t *node);
void smf_charging_recovery_handle_pfcp(ogs_pfcp_node_t *node,
        ogs_pfcp_xact_t *xact, ogs_pfcp_message_t *message);
void smf_charging_recovery_on_nchf(const smf_nchf_message_t *msg);
void smf_charging_recovery_assoc_unavailable(ogs_pfcp_node_t *node);
bool smf_charging_recovery_upf_restarted(ogs_pfcp_node_t *node,
        const char *session_id);

#ifdef __cplusplus
}
#endif

#endif /* SMF_CHARGING_RECOVERY_H */
