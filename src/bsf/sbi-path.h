#ifndef BSF_SBI_PATH_H
#define BSF_SBI_PATH_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

int bsf_sbi_open(void);
void bsf_sbi_close(void);

bool bsf_sbi_send_request(
        ogs_sbi_nf_instance_t *nf_instance, ogs_sbi_xact_t *xact);
int bsf_sbi_discover_and_send(
        OpenAPI_service_name_e service_name,
        ogs_sbi_discovery_option_t *discovery_option,
        ogs_sbi_request_t *(*build)(bsf_sess_t *sess, void *data),
        bsf_sess_t *sess, ogs_sbi_stream_t *stream, void *data);

void bsf_sbi_send_response(ogs_sbi_stream_t *stream, int status);

#ifdef __cplusplus
}
#endif

#endif /* BSF_SBI_PATH_H */
