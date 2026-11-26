#ifndef AF_SM_H
#define AF_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void af_state_initial(ogs_fsm_t *s, af_event_t *e);
void af_state_final(ogs_fsm_t *s, af_event_t *e);
void af_state_operational(ogs_fsm_t *s, af_event_t *e);
void af_state_exception(ogs_fsm_t *s, af_event_t *e);

#define af_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, af_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* AF_SM_H */
