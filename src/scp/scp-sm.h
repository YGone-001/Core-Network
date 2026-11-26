#ifndef SCP_SM_H
#define SCP_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void scp_state_initial(ogs_fsm_t *s, scp_event_t *e);
void scp_state_final(ogs_fsm_t *s, scp_event_t *e);
void scp_state_operational(ogs_fsm_t *s, scp_event_t *e);
void scp_state_exception(ogs_fsm_t *s, scp_event_t *e);

#define scp_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, scp_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* SCP_SM_H */
