#ifndef UDM_SM_H
#define UDM_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void udm_state_initial(ogs_fsm_t *s, udm_event_t *e);
void udm_state_final(ogs_fsm_t *s, udm_event_t *e);
void udm_state_operational(ogs_fsm_t *s, udm_event_t *e);

void udm_ue_state_initial(ogs_fsm_t *s, udm_event_t *e);
void udm_ue_state_final(ogs_fsm_t *s, udm_event_t *e);
void udm_ue_state_operational(ogs_fsm_t *s, udm_event_t *e);
void udm_ue_state_exception(ogs_fsm_t *s, udm_event_t *e);

void udm_sess_state_initial(ogs_fsm_t *s, udm_event_t *e);
void udm_sess_state_final(ogs_fsm_t *s, udm_event_t *e);
void udm_sess_state_operational(ogs_fsm_t *s, udm_event_t *e);
void udm_sess_state_exception(ogs_fsm_t *s, udm_event_t *e);

#define udm_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, udm_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* UDM_SM_H */
