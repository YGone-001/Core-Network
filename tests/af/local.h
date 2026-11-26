#ifndef AF_LOCAL_H
#define AF_LOCAL_H

#include "sbi-path.h"

#ifdef __cplusplus
extern "C" {
#endif

/* forward declaration */
typedef enum {
    AF_LOCAL_BASE = 0,

    AF_LOCAL_DISCOVER_AND_SEND,
    AF_LOCAL_SEND_TO_PCF,

    MAX_NUM_OF_AF_LOCAL,

} af_local_e;

const char *af_local_get_name(af_local_e id);

void af_local_discover_and_send(
        OpenAPI_service_name_e service_name,
        af_sess_t *sess, void *data,
        ogs_sbi_request_t *(*build)(af_sess_t *sess, void *data));

void af_local_send_to_pcf(
        af_sess_t *sess, void *data,
        ogs_sbi_request_t *(*build)(af_sess_t *sess, void *data));

#ifdef __cplusplus
}
#endif

#endif /* AF_LOCAL_H */
