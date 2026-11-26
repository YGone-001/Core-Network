#ifndef PCF_SM_H
#define PCF_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void pcf_state_initial(ogs_fsm_t *s, pcf_event_t *e);
void pcf_state_final(ogs_fsm_t *s, pcf_event_t *e);
void pcf_state_operational(ogs_fsm_t *s, pcf_event_t *e);

void pcf_am_state_initial(ogs_fsm_t *s, pcf_event_t *e);
void pcf_am_state_final(ogs_fsm_t *s, pcf_event_t *e);
void pcf_am_state_operational(ogs_fsm_t *s, pcf_event_t *e);
void pcf_am_state_deleted(ogs_fsm_t *s, pcf_event_t *e);
void pcf_am_state_exception(ogs_fsm_t *s, pcf_event_t *e);

void pcf_sm_state_initial(ogs_fsm_t *s, pcf_event_t *e);
void pcf_sm_state_final(ogs_fsm_t *s, pcf_event_t *e);
void pcf_sm_state_operational(ogs_fsm_t *s, pcf_event_t *e);
void pcf_sm_state_deleted(ogs_fsm_t *s, pcf_event_t *e);
void pcf_sm_state_exception(ogs_fsm_t *s, pcf_event_t *e);

#define pcf_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, pcf_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* PCF_SM_H */
