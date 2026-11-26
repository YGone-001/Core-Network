#ifndef SMF_TIMER_H
#define SMF_TIMER_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* forward declaration */
typedef enum {
    SMF_TIMER_BASE = OGS_MAX_NUM_OF_PROTO_TIMER,

    SMF_TIMER_PFCP_ASSOCIATION,
    SMF_TIMER_PFCP_NO_HEARTBEAT,
    SMF_TIMER_PFCP_NO_ESTABLISHMENT_RESPONSE,
    SMF_TIMER_PFCP_NO_DELETION_RESPONSE,

    MAX_NUM_OF_SMF_TIMER,

} smf_timer_e;

const char *smf_timer_get_name(int timer_id);

void smf_timer_pfcp_association(void *data);
void smf_timer_pfcp_no_heartbeat(void *data);

#ifdef __cplusplus
}
#endif

#endif /* SMF_TIMER_H */
