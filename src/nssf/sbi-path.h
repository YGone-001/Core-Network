#ifndef NSSF_SBI_PATH_H
#define NSSF_SBI_PATH_H

#include "context.h"
#include "nnssf-build.h"

#ifdef __cplusplus
extern "C" {
#endif

int nssf_sbi_open(void);
void nssf_sbi_close(void);

bool nssf_sbi_send_request(
        ogs_sbi_nf_instance_t *nf_instance, ogs_sbi_xact_t *xact);
int nssf_sbi_discover_and_send(
        OpenAPI_service_name_e service_name,
        ogs_sbi_discovery_option_t *discovery_option,
        ogs_sbi_request_t *(*build)(nssf_home_t *home, void *data),
        nssf_home_t *home, ogs_sbi_stream_t *stream, void *data);

#ifdef __cplusplus
}
#endif

#endif /* NSSF_SBI_PATH_H */
