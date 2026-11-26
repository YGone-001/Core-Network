#ifndef AF_SBI_PATH_H
#define AF_SBI_PATH_H

#include "nbsf-build.h"
#include "npcf-build.h"

#ifdef __cplusplus
extern "C" {
#endif

int af_sbi_open(void);
void af_sbi_close(void);

bool af_sbi_send_request(
        ogs_sbi_nf_instance_t *nf_instance, ogs_sbi_xact_t *xact);
void af_sbi_discover_and_send(
        OpenAPI_service_name_e service_name,
        ogs_sbi_discovery_option_t *discovery_option,
        ogs_sbi_request_t *(*build)(af_sess_t *sess, void *data),
        af_sess_t *sess, void *data);

void af_sbi_send_to_pcf(
        af_sess_t *sess, void *data,
        ogs_sbi_request_t *(*build)(af_sess_t *sess, void *data));

#ifdef __cplusplus
}
#endif

#endif /* AF_SBI_PATH_H */
