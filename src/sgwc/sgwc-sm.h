#ifndef SGWC_SM_H
#define SGWC_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void sgwc_state_initial(ogs_fsm_t *s, sgwc_event_t *e);
void sgwc_state_final(ogs_fsm_t *s, sgwc_event_t *e);
void sgwc_state_operational(ogs_fsm_t *s, sgwc_event_t *e);
void sgwc_state_exception(ogs_fsm_t *s, sgwc_event_t *e);

void sgwc_pfcp_state_initial(ogs_fsm_t *s, sgwc_event_t *e);
void sgwc_pfcp_state_final(ogs_fsm_t *s, sgwc_event_t *e);
void sgwc_pfcp_state_will_associate(ogs_fsm_t *s, sgwc_event_t *e);
void sgwc_pfcp_state_associated(ogs_fsm_t *s, sgwc_event_t *e);
void sgwc_pfcp_state_exception(ogs_fsm_t *s, sgwc_event_t *e);

#define sgwc_sm_debug(__pe) \
    ogs_debug("%s(): %s\n", __func__, sgwc_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* !SGWC_SM_H */
