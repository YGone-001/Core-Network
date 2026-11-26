#ifndef SGWU_SM_H
#define SGWU_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void sgwu_state_initial(ogs_fsm_t *s, sgwu_event_t *e);
void sgwu_state_final(ogs_fsm_t *s, sgwu_event_t *e);
void sgwu_state_operational(ogs_fsm_t *s, sgwu_event_t *e);
void sgwu_state_exception(ogs_fsm_t *s, sgwu_event_t *e);

void sgwu_pfcp_state_initial(ogs_fsm_t *s, sgwu_event_t *e);
void sgwu_pfcp_state_final(ogs_fsm_t *s, sgwu_event_t *e);
void sgwu_pfcp_state_will_associate(ogs_fsm_t *s, sgwu_event_t *e);
void sgwu_pfcp_state_associated(ogs_fsm_t *s, sgwu_event_t *e);
void sgwu_pfcp_state_exception(ogs_fsm_t *s, sgwu_event_t *e);

#define sgwu_sm_debug(__pe) \
    ogs_debug("%s(): %s\n", __func__, sgwu_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* !SGWU_SM_H */
