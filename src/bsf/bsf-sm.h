#ifndef BSF_SM_H
#define BSF_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void bsf_state_initial(ogs_fsm_t *s, bsf_event_t *e);
void bsf_state_final(ogs_fsm_t *s, bsf_event_t *e);
void bsf_state_operational(ogs_fsm_t *s, bsf_event_t *e);
void bsf_state_exception(ogs_fsm_t *s, bsf_event_t *e);

#define bsf_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, bsf_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* BSF_SM_H */
