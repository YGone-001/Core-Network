#ifndef NRF_EVENT_H
#define NRF_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ogs_sbi_nf_instance_s ogs_sbi_nf_instance_t;
typedef struct ogs_sbi_subscription_data_s ogs_sbi_subscription_data_t;

typedef struct nrf_event_s {
    ogs_event_t h;

    ogs_sbi_nf_instance_t *nf_instance;
    ogs_sbi_subscription_data_t *subscription_data;
} nrf_event_t;

nrf_event_t *nrf_event_new(int id);

const char *nrf_event_get_name(nrf_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* NRF_EVENT_H */
