#ifndef AUSF_SM_H
#define AUSF_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void ausf_state_initial(ogs_fsm_t *s, ausf_event_t *e);
void ausf_state_final(ogs_fsm_t *s, ausf_event_t *e);
void ausf_state_operational(ogs_fsm_t *s, ausf_event_t *e);

void ausf_ue_state_initial(ogs_fsm_t *s, ausf_event_t *e);
void ausf_ue_state_final(ogs_fsm_t *s, ausf_event_t *e);
void ausf_ue_state_operational(ogs_fsm_t *s, ausf_event_t *e);
void ausf_ue_state_deleted(ogs_fsm_t *s, ausf_event_t *e);
void ausf_ue_state_exception(ogs_fsm_t *s, ausf_event_t *e);

#define ausf_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, ausf_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* AUSF_SM_H */
