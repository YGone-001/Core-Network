#ifndef NRF_TIMER_H
#define NRF_TIMER_H

#include "ogs-core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* forward declaration */
typedef enum {
    NRF_TIMER_BASE = OGS_MAX_NUM_OF_PROTO_TIMER,

    NRF_TIMER_NF_INSTANCE_NO_HEARTBEAT,
    NRF_TIMER_SUBSCRIPTION_VALIDITY,
    NRF_TIMER_SBI_CLIENT_WAIT,

    MAX_NUM_OF_NRF_TIMER,

} nrf_timer_e;

const char *nrf_timer_get_name(int timer_id);

void nrf_timer_nf_instance_no_heartbeat(void *data);
void nrf_timer_subscription_validity(void *data);

#ifdef __cplusplus
}
#endif

#endif /* NRF_TIMER_H */
