#ifndef NRF_SBI_PATH_H
#define NRF_SBI_PATH_H

#include "ogs-sbi.h"
#include "nnrf-build.h"

#ifdef __cplusplus
extern "C" {
#endif

int nrf_sbi_open(void);
void nrf_sbi_close(void);

bool nrf_nnrf_nfm_send_nf_status_notify(
        ogs_sbi_subscription_data_t *subscription_data,
        OpenAPI_notification_event_type_e event,
        ogs_sbi_nf_instance_t *nf_instance);
bool nrf_nnrf_nfm_send_nf_status_notify_all(
        OpenAPI_notification_event_type_e event,
        ogs_sbi_nf_instance_t *nf_instance);

#ifdef __cplusplus
}
#endif

#endif /* NRF_SBI_PATH_H */
