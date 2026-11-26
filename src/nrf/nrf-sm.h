#ifndef NRF_SM_H
#define NRF_SM_H

#include "event.h"

#ifdef __cplusplus
extern "C" {
#endif

void nrf_state_initial(ogs_fsm_t *s, nrf_event_t *e);
void nrf_state_final(ogs_fsm_t *s, nrf_event_t *e);
void nrf_state_operational(ogs_fsm_t *s, nrf_event_t *e);

void nrf_nf_fsm_init(ogs_sbi_nf_instance_t *nf_instance);
void nrf_nf_fsm_fini(ogs_sbi_nf_instance_t *nf_instance);

void nrf_nf_state_initial(ogs_fsm_t *s, nrf_event_t *e);
void nrf_nf_state_final(ogs_fsm_t *s, nrf_event_t *e);
void nrf_nf_state_will_register(ogs_fsm_t *s, nrf_event_t *e);
void nrf_nf_state_registered(ogs_fsm_t *s, nrf_event_t *e);
void nrf_nf_state_de_registered(ogs_fsm_t *s, nrf_event_t *e);
void nrf_nf_state_exception(ogs_fsm_t *s, nrf_event_t *e);

#define nrf_sm_debug(__pe) \
    ogs_debug("%s(): %s", __func__, nrf_event_get_name(__pe))

#ifdef __cplusplus
}
#endif

#endif /* NRF_SM_H */
