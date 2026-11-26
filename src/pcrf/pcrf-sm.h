#ifndef PCRF_SM_H
#define PCRF_SM_H

#include "pcrf-event.h"
#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

void pcrf_state_initial(ogs_fsm_t *s, pcrf_event_t *e);
void pcrf_state_final(ogs_fsm_t *s, pcrf_event_t *e);
void pcrf_state_operational(ogs_fsm_t *s, pcrf_event_t *e);
void pcrf_state_exception(ogs_fsm_t *s, pcrf_event_t *e);

#define pcrf_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, pcrf_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* PCRF_SM_H */
