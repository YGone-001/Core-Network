#ifndef UDR_SM_H
#define UDR_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void udr_state_initial(ogs_fsm_t *s, udr_event_t *e);
void udr_state_final(ogs_fsm_t *s, udr_event_t *e);
void udr_state_operational(ogs_fsm_t *s, udr_event_t *e);

void udr_nf_fsm_init(ogs_sbi_nf_instance_t *nf_instance);
void udr_nf_fsm_fini(ogs_sbi_nf_instance_t *nf_instance);

void udr_nf_state_initial(ogs_fsm_t *s, udr_event_t *e);
void udr_nf_state_final(ogs_fsm_t *s, udr_event_t *e);
void udr_nf_state_will_register(ogs_fsm_t *s, udr_event_t *e);
void udr_nf_state_registered(ogs_fsm_t *s, udr_event_t *e);
void udr_nf_state_de_registered(ogs_fsm_t *s, udr_event_t *e);
void udr_nf_state_exception(ogs_fsm_t *s, udr_event_t *e);

#define udr_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, udr_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* UDR_SM_H */
