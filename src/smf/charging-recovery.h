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
void smf_charging_recovery_process_operator_requests(void);
bool smf_charging_recovery_upf_restarted(ogs_pfcp_node_t *node,
        const char *session_id);
bool smf_charging_recovery_mark_unresolved(ogs_pfcp_node_t *node,
        const char *session_id, uint32_t cls, const char *note);
bool smf_charging_recovery_mark_usage_range(ogs_pfcp_node_t *node,
        const char *session_id, uint64_t raw_ul, uint64_t raw_dl,
        uint64_t cum_ul, uint64_t cum_dl, uint32_t urr_id,
        uint32_t ur_seqn, bool ur_seqn_valid, const char *note);
bool smf_charging_recovery_mark_release_unresolved(ogs_pfcp_node_t *node,
        const char *session_id, const char *note, uint64_t used,
        uint64_t ul_octets, uint64_t dl_octets, uint32_t http_status,
        uint32_t cls);

#ifdef __cplusplus
}
#endif

#endif /* SMF_CHARGING_RECOVERY_H */
