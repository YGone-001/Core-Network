#ifndef NSSF_SM_H
#define NSSF_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void nssf_state_initial(ogs_fsm_t *s, nssf_event_t *e);
void nssf_state_final(ogs_fsm_t *s, nssf_event_t *e);
void nssf_state_operational(ogs_fsm_t *s, nssf_event_t *e);

#define nssf_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, nssf_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* NSSF_SM_H */
